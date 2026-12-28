// Outdoor light through openings: the production story grid walk, the roofed rooms' doors and the door visibility test
// (extracted by run.ps1) on synthetic grids. A colonnade-like roofed room 4 x 4 m with an arch two cells wide on its -z
// wall, room 0 all around. Then the outside walls' copy (FillWallPatches, SegPass): the arch, a window and a half wall in a
// copied wall, the ground shade through a door (ground_lamp_shadow.h) and an arch's curve from a mask (BakedMask).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include "features/lamp_visibility.h"
#include "features/ground_lamp_shadow.h" // (wall_openings.h)
#include "features/ground_light_gate.h"
#include "features/lamp_cap_shadow.h"
#include "features/wall_sample_span.h"
#include "features/inner_retry.h"
#include "features/lamp_reach.h"
#include "features/rig_cut.h"
#include "features/opening_lamp_balance.h"
#include "features/cut_close_hold.h"
#include "features/gpu_lamp_law.h"
using DWORD = unsigned long;
constexpr uint64_t kOvalMask = 0xB1A6D819077551B7ull, kArchEnd = 0xC2F2066D42A76352ull, kThreeCellMiddle = 0x03EBF4F1E3F162E4ull;
struct Xform {
    float r[4][4];
};
void ToLocal(const Xform& x, const float* w, float* l) {
    for (int k = 0; k < 3; k++) l[k] = w[0] * x.r[0][k] + w[1] * x.r[1][k] + w[2] * x.r[2][k] + x.r[3][k];
}
inline int Quadrant(float fx, float fz) { return LampVis::Quadrant(fx, fz); }
enum : uint8_t { kCutUnknown = 0, kCutDoor = 1, kCutWindow = 2, kCutArch = 3, kCutGate = 4 };
#include "extracted_roofed.h"
std::mutex g_cutMx;
std::map<std::pair<uint64_t, int>, StoryCuts> g_cuts;
std::vector<std::tuple<uint64_t, int, DWORD>> g_cutDirty;
std::vector<std::pair<uint64_t, int>> g_cutRoomZero;
#include "extracted_cuts.h"

int checks = 0, failures = 0;
void Check(bool ok, const char* text) {
    ++checks;
    if (!ok) {
        ++failures;
        std::printf("FAIL: %s\n", text);
    }
}

// (2.15.3) the share a window's glass and frame pass (a glazed door's too)
bool Glass(float pass) { return std::fabs(pass - WallOpenings::kWindowPass) < 0.01f; }

struct Builder {
    StoryGrid g;
    Builder(int w, int h) {
        g.w = w, g.h = h;
        const size_t nt = static_cast<size_t>(w) * h;
        g.zl.assign(static_cast<size_t>(h + 1) * w, -1);
        g.xl.assign(static_cast<size_t>(w + 1) * h, -1);
        g.dg.assign(2 * nt, -1);
        g.flags.assign(nt, 0);
        g.ceil.assign(nt, 1e9f);
        g.quad.assign(4 * nt, 0);
    }
    void Room(int x0, int z0, int x1, int z1, int id, bool roofed) {
        for (int z = z0; z < z1; z++)
            for (int x = x0; x < x1; x++) {
                const size_t ti = static_cast<size_t>(z) * g.w + x;
                for (int q = 0; q < 4; q++) g.quad[4 * ti + q] = id;
                g.ceil[ti] = 3.0f; // floor 0 + 3 m
                if (roofed) g.flags[ti] |= 0xF0;
            }
    }
    int32_t Wall(bool zl, int a, int b) { // zl: the edge (a, b)-(a + 1, b); else (a, b)-(a, b + 1)
        const int32_t idx = static_cast<int32_t>(g.edges.size());
        GridEdge e;
        e.foot = 0.0f, e.base = 0.0f, e.topL = e.topM = e.topR = 3.0f, e.faces = 1;
        g.edges.push_back(e);
        (zl ? g.zl[static_cast<size_t>(b) * g.w + a] : g.xl[static_cast<size_t>(b) * (g.w + 1) + a]) = idx;
        g.minFoot = 0.0f;
        return idx;
    }
    void Open(int32_t idx, uint8_t kind, float sill, float head, float u0, float u1) {
        GridOpening o;
        o.kind = kind, o.sill = sill, o.u0 = u0, o.u1 = u1;
        for (float& h : o.head) h = head;
        g.openings.push_back(o);
        g.edges[static_cast<size_t>(idx)].open = static_cast<uint16_t>(g.openings.size());
    }
    // the roofed room 48 on tiles x 4..7, z 4..7, walled all round; arch: the cells x = 5 and 6 of its -z wall
    void Colonnade(bool arch) {
        Room(4, 4, 8, 8, 48, true);
        for (int x = 4; x < 8; x++) {
            const int32_t s = Wall(true, x, 4);
            Wall(true, x, 8);
            if (arch && x == 5) Open(s, kCutArch, 0.0f, 2.4f, 0.03f, 1.0f);
            if (arch && x == 6) Open(s, kCutArch, 0.0f, 2.4f, 0.0f, 0.97f);
        }
        for (int z = 4; z < 8; z++) Wall(false, 4, z), Wall(false, 8, z);
    }
};

float Pass(const StoryGrid& g, float ax, float ay, float az, float bx, float by, float bz, GridWhy* out = nullptr) {
    const float A[3] = {ax, ay, az}, B[3] = {bx, by, bz};
    GridWhy why{};
    const float p = GridPassImpl(g, A, B, why);
    if (out) *out = why;
    return p;
}

// The outside walls' copy (render thread tests and the ground shade): world = lot space here (identity matrix, lot origin 0)
Xform Identity() {
    Xform x{};
    x.r[0][0] = x.r[1][1] = x.r[2][2] = x.r[3][3] = 1.0f;
    return x;
}
float SegShare(const StoryWallCopy& c, size_t i, float lx, float ly, float lz, float px, float py, float pz) {
    const float L[3] = {lx, ly, lz}, P[3] = {px, py, pz};
    int why = 0;
    float u = 0, y = 0;
    return SegPass(c.segs[i], c.patches.data(), L, P, 1.0f, why, u, y);
}
void WallCopyChecks() {
    Builder b(12, 12);
    b.Colonnade(true);
    b.g.xf = Identity();
    // the arcade's -z wall copied both ways (a face run toward +x and one toward -x), and a diagonal wall off the grid
    StoryWallCopy c;
    c.segs.push_back(WallSeg{4.0f, 4.0f, 8.0f, 4.0f, 0.0f, 3.0f});
    c.segs.push_back(WallSeg{8.0f, 4.0f, 4.0f, 4.0f, 0.0f, 3.0f});
    c.segs.push_back(WallSeg{0.0f, 0.0f, 3.0f, 3.0f, 0.0f, 3.0f});
    FillWallPatches(b.g, c);
    Check(c.segs[0].pn == 2 && c.segs[1].pn == 2 && c.opened == 4, "the copied wall takes the arch's two cells, both ways");
    Check(c.segs[2].pn == 0 && c.skipped == 1, "a diagonal wall keeps no patch (whole)");
    for (size_t i = 0; i < 2; i++) {
        // a lamp inside the arcade (a garden post under its roof) and points on the grass outside
        Check(SegShare(c, i, 6.0f, 0.9f, 6.0f, 6.0f, 0.0f, 1.0f) >= 0.99f, "inside the arcade: the ground outside the arch is lit");
        Check(SegShare(c, i, 6.0f, 0.9f, 6.0f, 5.2f, 0.0f, 1.0f) >= 0.99f, "and a slanted ray through the arch too");
        Check(SegShare(c, i, 4.5f, 0.9f, 6.0f, 4.5f, 0.5f, 1.0f) == 0.0f, "a ray through the solid cell beside the arch is blocked");
        Check(SegShare(c, i, 6.0f, 2.9f, 6.0f, 6.0f, 2.9f, 1.0f) == 0.0f, "a ray above the arch's head is blocked");
        const float rim = SegShare(c, i, 5.03f, 1.0f, 6.0f, 5.03f, 1.0f, 1.0f);
        Check(rim > 0.3f && rim < 0.7f, "at the arch's jamb: half the light (the soft rim)");
        Check(SegShare(c, i, 6.0f, 1.0f, 6.0f, 6.0f, 1.0f, 1.0f) >= 0.99f, "the seam between the arch's two cells has no rim");
    }
    // a window (sill 0.85) and a half wall on another wall
    Builder w(12, 12);
    w.g.xf = Identity();
    const int32_t win = w.Wall(true, 2, 6);
    w.Wall(true, 3, 6);
    const int32_t half = w.Wall(true, 4, 6);
    w.Open(win, kCutWindow, 0.85f, 2.25f, 0.1f, 0.9f);
    GridEdge& he = w.g.edges[static_cast<size_t>(half)];
    he.half = true, he.topL = he.topM = he.topR = 1.0f;
    StoryWallCopy cw;
    cw.segs.push_back(WallSeg{2.0f, 6.0f, 5.0f, 6.0f, 0.0f, 3.0f});
    FillWallPatches(w.g, cw);
    Check(cw.segs[0].pn == 2 && cw.opened == 1 && cw.lowered == 1, "a window and a half wall: two patches");
    Check(SegShare(cw, 0, 2.5f, 1.5f, 3.0f, 2.5f, 1.5f, 9.0f) >= 0.99f, "through the window: lit");
    Check(SegShare(cw, 0, 2.5f, 0.4f, 3.0f, 2.5f, 0.4f, 9.0f) == 0.0f, "under the window's sill: blocked");
    Check(SegShare(cw, 0, 4.5f, 1.5f, 3.0f, 4.5f, 1.5f, 9.0f) >= 0.99f, "over the half wall: lit");
    Check(SegShare(cw, 0, 4.5f, 0.5f, 3.0f, 4.5f, 0.5f, 9.0f) == 0.0f, "under the half wall's top: blocked");
    Check(SegShare(cw, 0, 3.5f, 1.5f, 3.0f, 3.5f, 1.5f, 9.0f) == 0.0f, "the whole cell between: blocked");
    // a wall with no opening known (no grid edge under it): whole
    Builder e(12, 12);
    e.g.xf = Identity();
    StoryWallCopy ce;
    ce.segs.push_back(WallSeg{2.0f, 6.0f, 5.0f, 6.0f, 0.0f, 3.0f});
    FillWallPatches(e.g, ce);
    Check(ce.segs[0].pn == 0 && SegShare(ce, 0, 2.5f, 1.5f, 3.0f, 2.5f, 1.5f, 9.0f) == 0.0f, "no grid wall under the copy: the wall stays whole");

    // the ground shade through a door: a 6 m wall along z = 4 with a door in its cell x = 2..3, a post 2 m in front
    {
        using namespace GroundShadow;
        Builder d(12, 12);
        d.g.xf = Identity();
        for (int x = 0; x < 6; x++) {
            const int32_t s = d.Wall(true, x, 4);
            if (x == 2) d.Open(s, kCutDoor, 0.0f, 2.2f, 0.08f, 0.92f);
        }
        StoryWallCopy cd;
        cd.segs.push_back(WallSeg{0.0f, 4.0f, 6.0f, 4.0f, 0.0f, 3.0f});
        FillWallPatches(d.g, cd);
        Wall gw{0.0f, 4.0f, 6.0f, 4.0f, 0.0f, 3.0f};
        gw.p0 = cd.segs[0].p0, gw.pn = cd.segs[0].pn;
        const Lamp L{2.5f, 1.0f, 2.0f, 40.0f}; // (a strong post: its stamp outweighs the pass's other light behind the wall)
        Check(Pass(L, 2.5f, 0.0f, 5.5f, gw, cd.patches.data()) >= 0.99f, "ground behind the door: lit");
        Check(Pass(L, 4.5f, 0.0f, 7.5f, gw, cd.patches.data()) == 0.0f, "ground behind the wall beside it: dark");
        Check(Pass(L, 2.5f, 0.0f, 5.5f, gw, nullptr) == 0.0f, "the same wall with no patches: dark (as before)");
        Grid g;
        g.w = g.h = 32; // 8 x 8 m at 4 texels a metre, lot = world
        ShadeJob job;
        job.Init(g, {L}, {gw}, cd.patches);
        Check(job.Step([] { return true; }) && job.Result().size() == 32u * 32u, "the shade job finishes");
        const auto at = [&](float x, float z) { return job.Result()[static_cast<size_t>(z * 4.0f) * 32 + static_cast<size_t>(x * 4.0f)]; };
        Check(at(2.5f, 5.6f) > 200, "the shade: the patch of ground through the door keeps the lamp's light");
        Check(at(5.0f, 6.5f) < 60, "the shade: behind the wall it is dark");
        Check(job.Through() > 0, "the shade counts the texels lit through the opening");
        ShadeJob whole;
        Wall gw2 = gw;
        gw2.pn = 0;
        whole.Init(g, {L}, {gw2});
        whole.Step([] { return true; });
        Check(whole.Result()[static_cast<size_t>(5.6f * 4.0f) * 32 + 10] < 60, "the shade with a whole wall: dark behind the door (as before)");
    }

    // a round head from the baked table: an arch's end cell, u 0.11 .. 1, sill 0, head 2.34 at its jamb rising to 2.79
    {
        WallOpenings::MaskShape m;
        Check(WallOpenings::BakedMask(kArchEnd, false, m), "the table holds the mask");
        Check(std::fabs(m.u0 - 0.11f) < 0.01f && m.u1 == 1.0f && m.sill == 0.0f, "its span and sill");
        Check(m.head[4] > 2.75f && m.head[0] < m.head[4] - 0.4f, "its head is a curve: low at the jamb, high at the crown");
        Builder sb(12, 12);
        sb.g.xf = Identity();
        const int32_t idx = sb.Wall(true, 3, 4);
        sb.Open(idx, kCutArch, m.sill, 2.4f, m.u0, m.u1);
        for (int k = 0; k < WallOpenings::kProfile; k++) sb.g.openings.back().head[k] = m.head[k];
        StoryWallCopy cs;
        cs.segs.push_back(WallSeg{3.0f, 4.0f, 4.0f, 4.0f, 0.0f, 3.0f});
        FillWallPatches(sb.g, cs);
        const float corner = SegShare(cs, 0, 3.13f, 2.6f, 3.0f, 3.13f, 2.6f, 6.0f), middle = SegShare(cs, 0, 3.8f, 2.6f, 3.0f, 3.8f, 2.6f, 6.0f);
        Check(middle >= 0.99f && corner == 0.0f, "through the arch's curve: lit under its crown, blocked in its corner at the same height");
        GridWhy gwy{};
        const float A[3] = {3.8f, 2.6f, 3.0f}, B[3] = {3.8f, 2.6f, 6.0f}, C[3] = {3.13f, 2.6f, 3.0f}, D[3] = {3.13f, 2.6f, 6.0f};
        Check(GridPassImpl(sb.g, A, B, gwy) >= 0.99f && GridPassImpl(sb.g, C, D, gwy) == 0.0f, "the room solves' grid walk takes the same curve");
    }
}

// "Doors block light": the noted cuts of a story placed on its grid (PlaceGridOpenings, production) with doors closed or open
// for lamps. The roofed room 48 (x 4..7, z 4..7) with two cuts on its -z wall at cells x = 5 and 6.
struct DoorRule {
    Builder b{12, 12};
    std::vector<std::pair<uint32_t, CutRec>> cuts;
    std::unordered_set<uint32_t> glazed;
    // lights: window lights (lot space) the glass test takes (GlazedCuts, production) before the cuts are placed
    explicit DoorRule(uint8_t k5, uint8_t k6, bool doorsBlock, const std::vector<GlassLight>& lights = {}) {
        b.Room(4, 4, 8, 8, 48, true);
        for (int x = 4; x < 8; x++) b.Wall(true, x, 4), b.Wall(true, x, 8);
        for (int z = 4; z < 8; z++) b.Wall(false, 4, z), b.Wall(false, 8, z);
        b.g.xf = Identity();
        CutRec r5, r6;
        r5.kind = k5, r6.kind = k6;
        cuts.emplace_back(EdgeKey(5, 4, 6, 4), r5);
        cuts.emplace_back(EdgeKey(6, 4, 7, 4), r6);
        if (doorsBlock) GlazedCuts(b.g, cuts, lights, glazed);
        PlaceGridOpenings(b.g, cuts, doorsBlock, glazed, [](const CutRec&, GridOpening&) {});
    }
    size_t Doors() {
        YardOutline o;
        std::vector<RoofedDoor> doors;
        RoofedDoors(b.g, 48, nullptr, 0, o, doors);
        return doors.size();
    }
    float Through() { return Pass(b.g, 6.5f, 1.5f, 1.0f, 6.5f, 1.5f, 6.5f); } // a lamp in front, a point inside, through cell x = 6
    int Patches() {
        StoryWallCopy c;
        c.segs.push_back(WallSeg{4.0f, 4.0f, 8.0f, 4.0f, 0.0f, 3.0f});
        FillWallPatches(b.g, c);
        return c.opened;
    }
};
// The baked masks: lookup, the mirror by orientation, and the jambs that stay between two masks side by side
void BakedMaskChecks() {
    using namespace WallOpenings;
    bool sorted = true;
    for (size_t i = 1; i < std::size(kMasks); i++) sorted = sorted && kMasks[i - 1].instance < kMasks[i].instance;
    Check(sorted, "the mask table is sorted");
    for (const MaskEntry& e : kMasks) sorted = sorted && e.shape < std::size(kMaskShapes);
    Check(sorted, "each mask names a shape");
    MaskShape m, r;
    Check(!BakedMask(0x1234ull, false, m), "a mask not in the table (custom content) keeps its kind's shape");
    Check(BakedMask(kArchEnd, false, m) && BakedMask(kArchEnd, true, r), "the arch's end cell is in the table");
    Check(m.u0 > 0.05f && m.u1 == 1.0f && r.u0 == 0.0f && std::fabs(r.u1 - (1.0f - m.u0)) < 1e-6f && r.head[0] == m.head[4] && r.head[4] == m.head[0] && r.sill == m.sill, "a mask running back is mirrored");
    Check(!MaskRunsBack(0) && !MaskRunsBack(1) && MaskRunsBack(2) && MaskRunsBack(3) && MaskRunsBack(4) && MaskRunsBack(5) && !MaskRunsBack(6) && !MaskRunsBack(7), "orientations 2 to 5 run back");
    const auto placed = [](uint64_t mask5, uint64_t mask6) {
        auto d = std::make_unique<DoorRule>(kCutWindow, kCutWindow, false);
        d->b.g.openings.clear(), d->b.g.cutsOnWall = 0;
        for (GridEdge& e : d->b.g.edges) e.open = 0;
        d->cuts[0].second.tgi[0] = static_cast<uint32_t>(mask5), d->cuts[0].second.tgi[1] = static_cast<uint32_t>(mask5 >> 32);
        d->cuts[1].second.tgi[0] = static_cast<uint32_t>(mask6), d->cuts[1].second.tgi[1] = static_cast<uint32_t>(mask6 >> 32);
        PlaceGridOpenings(d->b.g, d->cuts, false, {}, [](const CutRec& rec, GridOpening& o) {
            MaskShape s;
            if (!BakedMask(static_cast<uint64_t>(rec.tgi[1]) << 32 | rec.tgi[0], MaskRunsBack(rec.orient), s)) return;
            o.sill = s.sill, o.u0 = s.u0, o.u1 = s.u1, o.shaped = 1;
            for (int k = 0; k < kProfile; k++) o.head[k] = s.head[k];
        });
        return d;
    };
    const auto twoOvals = placed(kOvalMask, kOvalMask);
    Check(twoOvals->b.g.openings[0].u1 < 0.8f && twoOvals->b.g.openings[1].u0 > 0.2f, "two masked windows side by side keep the wall between them");
    const auto wide = placed(kThreeCellMiddle, kThreeCellMiddle);
    Check(wide->b.g.openings[0].u1 == 1.0f && wide->b.g.openings[1].u0 == 0.0f, "cells of one wide hole stay joined");
    const auto plain = placed(0, 0);
    Check(plain->b.g.openings[0].shaped == 0 && plain->b.g.openings[0].u1 == 1.0f, "unmasked neighbours lose the jamb as before");
}
// A window cut on a diagonal wall opens that diagonal (before the fix it opened the edge along x at its low corner instead), and two
// windows side by side along the diagonal lose their shared jamb
void DiagonalCutChecks() {
    Builder b(12, 12);
    GridEdge e;
    e.foot = 0.0f, e.base = 0.0f, e.topL = e.topM = e.topR = 3.0f, e.faces = 1;
    const auto diag = [&](int x, int z, int k) {
        b.g.edges.push_back(e);
        return b.g.dg[2 * (static_cast<size_t>(z) * b.g.w + x) + k] = static_cast<int32_t>(b.g.edges.size() - 1);
    };
    const int32_t up0 = diag(3, 3, 0), up1 = diag(4, 4, 0), down = diag(6, 3, 1), axis = b.Wall(true, 3, 3);
    std::vector<std::pair<uint32_t, CutRec>> cuts;
    CutRec w;
    w.kind = kCutWindow;
    cuts.emplace_back(EdgeKey(3, 3, 4, 4), w), cuts.emplace_back(EdgeKey(4, 4, 5, 5), w), cuts.emplace_back(EdgeKey(6, 4, 7, 3), w);
    PlaceGridOpenings(b.g, cuts, true, {}, [](const CutRec&, GridOpening&) {});
    const auto& E = b.g.edges;
    Check(E[up0].open && E[up1].open && E[down].open && !E[axis].open, "a diagonal window opens its diagonal wall, not the edge along x at its corner");
    Check(b.g.openings[E[up0].open - 1].u1 == 1.0f && b.g.openings[E[up1].open - 1].u0 == 0.0f, "two diagonal windows in a row share no jamb");
    // (an earlier log: 96 posts 'its key is not one side edge of a cell') a diagonal cut post is taken; a longer span is not
    Check(CutKeyOnCell(1, 1) && CutKeyOnCell(1, -1) && CutKeyOnCell(0, 1) && CutKeyOnCell(-1, 0) && !CutKeyOnCell(2, 0) && !CutKeyOnCell(1, 2) && !CutKeyOnCell(0, 0),
          "a cut post spans one side or the diagonal of a cell");
    // a diagonal window's light and a glass door's pane on its diagonal are found there (not on the edge along x at its corner)
    GlassLight onDiag{4.5f, 1.2f, 4.5f, 0.2f, 0.4f, 0.2f}, offDiag{4.5f, 1.2f, 4.0f, 0.0f, 0.0f, 0.0f};
    Check(WindowLightIn(b.g, EdgeKey(4, 4, 5, 5), {onDiag}) == 1 && WindowLightIn(b.g, EdgeKey(4, 4, 5, 5), {offDiag}) == 0,
          "a diagonal window's light is looked for on its diagonal");
    PaneShapes panes;
    WindowPanes(b.g, {{EdgeKey(4, 4, 5, 5), w}}, {onDiag}, panes);
    const auto p = panes.find(EdgeKey(4, 4, 5, 5));
    Check(p != panes.end() && std::fabs(p->second.u0 - 0.3f) < 0.02f && std::fabs(p->second.u1 - 0.7f) < 0.02f && std::fabs(p->second.sill - 0.8f) < 0.01f,
          "a diagonal window takes its pane's shape along the diagonal (u from the cell's low corner, over sqrt 2)");
    CutRec door;
    door.kind = kCutDoor;
    std::unordered_set<uint32_t> glazed;
    GlazedCuts(b.g, {{EdgeKey(6, 4, 7, 3), door}}, {GlassLight{6.5f, 1.0f, 3.5f}}, glazed);
    Check(glazed.count(EdgeKey(6, 4, 7, 3)) == 1, "a glass door in a diagonal wall is found on its diagonal");
    // a roofed room whose only openings are in diagonal walls: cell (5, 5) split by dg 0 (room 48 on quadrants 2, 3), cell
    // (7, 5) by dg 1 (room 48 on quadrants 3, 0), the yard (room 0) beyond; both doors are listed, from either side
    Builder r(12, 12);
    const auto split = [&](int x, int z, int k, std::array<int, 4> q) {
        const size_t ti = static_cast<size_t>(z) * r.g.w + x;
        for (int i = 0; i < 4; i++) r.g.quad[4 * ti + i] = q[static_cast<size_t>(i)];
        r.g.flags[ti] |= 0xF0;
        r.g.edges.push_back(e);
        r.g.dg[2 * ti + k] = static_cast<int32_t>(r.g.edges.size() - 1);
    };
    split(5, 5, 0, {0, 0, 48, 48}), split(7, 5, 1, {48, 0, 0, 48});
    PlaceGridOpenings(r.g, {{EdgeKey(5, 5, 6, 6), door}, {EdgeKey(7, 6, 8, 5), door}}, false, {}, [](const CutRec&, GridOpening&) {});
    YardOutline o;
    std::vector<RoofedDoor> rd;
    RoofedDoors(r.g, 48, nullptr, 0, o, rd);
    Check(rd.size() == 2 && rd[0].key == EdgeKey(5, 5, 6, 6) && rd[1].key == EdgeKey(7, 6, 8, 5) && rd[1].ax == 7.0f && rd[1].az == 6.0f,
          "a roofed room's doors in diagonal walls are listed (low-x end first)");
    std::vector<InnerDoor> in;
    InnerDoors(r.g, 0, nullptr, 0, in, 8);
    Check(in.size() == 2 && in[0].from == 48 && in[1].from == 48, "room 0 sees the roofed room's lamps through its diagonal doors");
    YardOutline o2;
    std::vector<RoofedDoor> none;
    RoofedDoors(r.g, 0, nullptr, 0, o2, none);
    Check(none.empty(), "room 0 lists no roofed doors of its own");
}
void DoorRuleChecks() {
    DiagonalCutChecks();
    Check(CutOpensForLamps(kCutArch, true) && CutOpensForLamps(kCutWindow, true), "doors block light: arches and windows stay open");
    Check(!CutOpensForLamps(kCutDoor, true) && !CutOpensForLamps(kCutGate, true) && !CutOpensForLamps(kCutUnknown, true), "doors, gates and unknown cuts close");
    Check(CutOpensForLamps(kCutDoor, false) && CutOpensForLamps(kCutUnknown, false), "option off: every cut is open (as before)");
    {
        DoorRule d(kCutDoor, kCutDoor, true);
        Check(d.b.g.openings.empty() && d.b.g.cutsOnWall == 0 && d.b.g.cutsClosed == 2 && d.b.g.kinds[kCutDoor] == 2 && d.b.g.doorsBlock, "a double door: counted, closed");
        Check(d.Doors() == 0, "a roofed room whose only openings are doors has no door to the outside (no outdoor lamp)");
        Check(d.Through() == 0.0f, "the grid walk: no light through a closed door");
        Check(d.Patches() == 0, "the outside walls' copy: no patch through a closed door");
    }
    {
        DoorRule d(kCutDoor, kCutDoor, false);
        Check(d.b.g.openings.size() == 2 && d.b.g.cutsClosed == 0 && d.b.g.kinds[kCutDoor] == 2, "option off: the double door is open");
        Check(d.b.g.openings[0].u1 == 1.0f || d.b.g.openings[1].u0 == 0.0f, "option off: no jamb between the two door cells (as before)");
        Check(d.Doors() == 2 && d.Through() >= 0.99f && d.Patches() == 2, "option off: doors, walk and copy as before");
    }
    {
        DoorRule d(kCutArch, kCutArch, true);
        Check(d.b.g.openings.size() == 2 && d.Doors() == 2 && d.Through() >= 0.99f && d.Patches() == 2, "doors block light: an arch passes");
    }
    {
        DoorRule d(kCutWindow, kCutWindow, true);
        Check(d.b.g.openings.size() == 2 && d.Doors() == 2 && d.Patches() == 2, "doors block light: a window passes");
        Check(Glass(d.Through()) && Pass(d.b.g, 6.5f, 0.4f, 1.0f, 6.5f, 0.4f, 6.5f) == 0.0f, "through the window's glass (its share), not under its sill");
    }
    {
        DoorRule d(kCutUnknown, kCutGate, true);
        Check(d.b.g.openings.empty() && d.b.g.cutsClosed == 2 && d.b.g.kinds[kCutUnknown] == 1 && d.b.g.kinds[kCutGate] == 1, "an unknown cut and a gate close (fail closed)");
        Check(d.Doors() == 0 && d.Through() == 0.0f, "and let no light in");
    }
    {
        DoorRule d(kCutUnknown, kCutUnknown, false);
        Check(d.b.g.openings.size() == 2 && d.b.g.openings[0].sill > 0.8f, "option off: an unknown cut is the window-sized hole (as before)");
    }
    {
        DoorRule d(kCutWindow, kCutDoor, true); // a window at x = 5 beside a closed door at x = 6
        Check(d.b.g.openings.size() == 1 && d.b.g.cutsClosed == 1, "a window beside a door: only the window opens");
        Check(d.b.g.openings[0].u1 < 1.0f, "the window keeps its jamb toward the closed door");
        Check(d.Through() == 0.0f && Glass(Pass(d.b.g, 5.5f, 1.5f, 1.0f, 5.5f, 1.5f, 6.5f)), "light through the window, not through the door");
    }
}

// Glass doors (2.12.4): a door cut whose cell holds a window light of the door (the base game's French, patio and arched
// doors give each pane one, about 1.2 to 1.8 m up and 0.05 m in front of the wall) is open for lamps while doors block
// light, with a door's opening (sill 0); a solid door (no window light), a fan light over the head, a window light of a
// neighbouring window or of a perpendicular wall leaves it closed. The double door of DoorRule: cells x = 5 and 6 of the
// wall z = 4, the room behind it at z > 4.
void GlassDoorChecks() {
    const GlassLight pane5{5.58f, 1.4f, 4.05f}, pane6{6.40f, 1.4f, 4.05f};
    {
        DoorRule d(kCutDoor, kCutDoor, true, {pane5, pane6}); // a French door: one window light per pane
        Check(d.glazed.size() == 2 && d.b.g.glassDoors == 2 && d.b.g.cutsClosed == 0 && d.b.g.openings.size() == 2, "a glazed double door opens both cells");
        Check(d.b.g.openings[0].sill == 0.0f && std::fabs(d.b.g.openings[0].head[2] - 2.2f) < 1e-6f, "with a door's opening: sill 0, head 2.2 m");
        Check(d.b.g.openings[0].u1 == 1.0f || d.b.g.openings[1].u0 == 0.0f, "no jamb between its two glazed cells");
        Check(d.Doors() == 2 && Glass(d.Through()) && d.Patches() == 2, "lamp light through the glass: roofed doors, grid walk and walls' copy");
        Check(Glass(Pass(d.b.g, 6.5f, 0.3f, 1.0f, 6.5f, 0.3f, 6.5f)), "low through the glass, as through a door (no sill)");
        Check(d.b.g.doorCuts.size() == 2 && d.b.g.glassSig == GlazedSig(d.glazed) && d.b.g.glassSig != GlazedSig({}), "the grid keeps its door cuts and its glass stamp");
        std::unordered_set<uint32_t> again;
        GlazedCuts(d.b.g, d.b.g.doorCuts, {pane5, pane6}, again);
        Check(GlazedSig(again) == d.b.g.glassSig, "the stamp is found again from the kept door cuts (EnsureStoryGrid)");
        GlazedCuts(d.b.g, d.b.g.doorCuts, {pane5}, again);
        Check(GlazedSig(again) != d.b.g.glassSig, "a window light gone changes the stamp");
    }
    {
        DoorRule d(kCutDoor, kCutDoor, true, {pane6}); // glass in one cell only (a door with one glazed leaf)
        Check(d.glazed.size() == 1 && d.glazed.count(EdgeKey(6, 4, 7, 4)) && d.b.g.openings.size() == 1 && d.b.g.cutsClosed == 1, "only the glazed cell opens");
        Check(d.b.g.openings[0].u0 > 0.0f, "it keeps its jamb toward the closed leaf");
        Check(Glass(d.Through()) && Pass(d.b.g, 5.5f, 1.5f, 1.0f, 5.5f, 1.5f, 6.5f) == 0.0f, "light through the glazed leaf, not the solid one");
    }
    {
        DoorRule d(kCutDoor, kCutDoor, true); // a solid door: no window light
        Check(d.glazed.empty() && d.b.g.openings.empty() && d.b.g.glassDoors == 0 && d.Through() == 0.0f, "a solid door stays closed");
    }
    {
        // a window light above the door's head (a fan light), one 0.5 m off the wall line (a window of the perpendicular wall
        // at the corner), one in the next cell along the wall (a window beside the door)
        DoorRule d(kCutDoor, kCutDoor, true, {GlassLight{5.5f, 2.57f, 4.05f}, GlassLight{5.05f, 1.4f, 4.5f}, GlassLight{7.5f, 1.4f, 4.05f}});
        Check(d.glazed.empty() && d.b.g.openings.empty() && d.Through() == 0.0f, "a fan light, a window round the corner and a window beside it open no door");
    }
    {
        DoorRule d(kCutDoor, kCutDoor, false, {pane5, pane6}); // doors do not block light: every door open, as before
        Check(d.glazed.empty() && d.b.g.glassDoors == 0 && d.b.g.openings.size() == 2 && d.b.g.doorCuts.empty(), "option off: doors open, no glass test");
    }
    {
        DoorRule d(kCutWindow, kCutArch, true, {pane5, pane6}); // a window and an arch are open anyway
        Check(d.glazed.empty() && d.b.g.glassDoors == 0 && d.b.g.openings.size() == 2, "windows and arches are not counted as glass doors");
    }
    {
        DoorRule d(kCutGate, kCutUnknown, true, {pane5, GlassLight{6.4f, 1.0f, 4.05f}}); // a gate with glass; an unknown cut with a light in its window hole
        Check(d.glazed.size() == 2 && d.b.g.openings.size() == 2, "a gate or an unknown cut with a window light in its hole opens too");
        Check(d.b.g.openings[1].sill > 0.8f || d.b.g.openings[0].sill > 0.8f, "the unknown cut keeps its kind's window-sized hole");
    }
}

// The room 48 (x 4..8, z 4..8) with cuts of several cells on its -z wall
struct CutRow {
    Builder b{12, 12};
    std::vector<std::pair<uint32_t, CutRec>> cuts;
    std::unordered_set<uint32_t> glazed;
    PaneShapes panes;
    CutRow() {
        b.Room(4, 4, 8, 8, 48, true);
        for (int x = 4; x < 8; x++) b.Wall(true, x, 4), b.Wall(true, x, 8);
        for (int z = 4; z < 8; z++) b.Wall(false, 4, z), b.Wall(false, 8, z);
        b.g.xf = Identity();
    }
    static uint32_t Key(int x) { return EdgeKey(x, 4, x + 1, 4); }
    void Cut(int x, int cells, uint8_t kind, uint32_t flags) { // one object, a piece a cell
        for (int k = 0; k < cells; k++) {
            CutRec r;
            r.kind = kind, r.flags = flags, r.piece = static_cast<uint8_t>(k), r.count = static_cast<uint8_t>(cells);
            cuts.emplace_back(Key(x + k), r);
        }
    }
    // as BuildStoryGrid places a story's cuts; returns the closed windows left out
    std::unordered_set<uint32_t> Place(const std::vector<GlassLight>& lights, bool doorsBlock = true) {
        std::unordered_set<uint32_t> byGlass, leftOut;
        WindowsByGlass(b.g, cuts, lights, byGlass);
        cuts = KeepBuiltWindows(b.g, cuts, lights, leftOut, &b.g.closedWindows);
        WindowPanes(b.g, cuts, lights, panes);
        glazed.clear();
        if (doorsBlock) GlazedCuts(b.g, cuts, lights, glazed, &panes);
        PlaceGridOpenings(b.g, cuts, doorsBlock, glazed, [](const CutRec&, GridOpening&) {}, &panes);
        return leftOut;
    }
    // EnsureStoryGrid's look at the kept cuts: the same stamps with the same lights
    bool Same(const std::vector<GlassLight>& lights) const {
        PaneShapes p;
        std::unordered_set<uint32_t> gl;
        WindowPanes(b.g, b.g.windowCuts, lights, p);
        GlazedCuts(b.g, b.g.doorCuts, lights, gl, &p);
        return GlazedSig(gl) == b.g.glassSig && PaneSig(p) == b.g.paneSig;
    }
    float At(float x, float y = 1.5f) const { return Pass(b.g, x, y, 1.0f, x, y, 6.5f); } // a lamp in front, a point inside, straight through
};
// A glazed door of several cells with one pane: the pane's light is centred in one cell, the glass lies over its neighbours too.
// And a cut of unknown kind with glass: a window (WindowsByGlass)
void WideGlassChecks() {
    {
        // a patio door three cells wide (x 4..7), one pane 2.4 m wide centred in its middle cell
        const std::vector<GlassLight> pane{{5.5f, 1.1f, 4.05f, 1.2f, 1.0f, 0.0f}, {5.5f, 1.1f, 3.95f, 1.2f, 1.0f, 0.0f}};
        CutRow d;
        d.Cut(4, 3, kCutDoor, 2);
        d.Place(pane);
        std::printf("wide glass door: its cells pass %.3f %.3f %.3f of the lamp\n", d.At(4.6f), d.At(5.5f), d.At(6.4f));
        Check(d.glazed.size() == 3 && d.b.g.glassDoors == 3 && d.b.g.cutsClosed == 0, "a wide pane opens every cell of its door it lies over");
        Check(Glass(d.At(4.6f)) && Glass(d.At(5.5f)) && Glass(d.At(6.4f)), "light through each of them, as through glass");
        Check(d.At(4.12f) < 0.05f && d.At(6.88f) < 0.05f, "an end cell is solid past its glass");
        Check(Glass(d.At(5.5f, 0.3f)) && d.b.g.paneSized == 0, "a door's hole from the floor; doors are not counted as sized windows");
        Check(d.Same(pane) && !d.Same({}), "the same lights: the grid stays; the lights gone: built again");
        // the same pane, a solid door of another product beside the door's last cell: that door stays shut
        CutRow s;
        s.Cut(4, 2, kCutDoor, 2);
        s.Cut(6, 1, kCutDoor, 0x80000002u);
        s.Place({{5.0f, 1.1f, 4.05f, 1.2f, 1.0f, 0.0f}});
        Check(s.glazed.size() == 2 && !s.glazed.count(CutRow::Key(6)) && s.At(6.5f) == 0.0f, "a pane reaching over the next object's cell opens nothing there");
        // a pane that only touches the next cell (under kPaneOverlap) does not open it
        CutRow t;
        t.Cut(5, 2, kCutDoor, 2);
        t.Place({{5.5f, 1.1f, 4.05f, 0.51f, 1.0f, 0.0f}});
        Check(t.glazed.size() == 1 && t.At(6.5f) == 0.0f, "a pane 1 cm over the next cell leaves it shut");
    }
    {
        // a window beside a solid door, its pane read wider than its cell; a fan light over the door, as wide as the door
        CutRow d;
        d.Cut(4, 1, kCutWindow, 4);
        d.Cut(5, 2, kCutDoor, 2);
        d.Place({{4.5f, 1.5f, 4.05f, 0.7f, 0.5f, 0.0f}, {6.0f, 2.55f, 4.05f, 0.9f, 0.2f, 0.0f}});
        Check(d.glazed.empty() && d.b.g.cutsClosed == 2 && d.At(5.5f) == 0.0f && d.At(6.5f) == 0.0f, "a solid door beside a window and under a fan light stays shut");
        Check(Glass(d.At(4.5f)), "the window beside it passes the light");
    }
    {
        // a window of unknown kind, two cells, one pane over both: sill 0.9, head 2.1
        const std::vector<GlassLight> pane{{5.9f, 1.5f, 4.05f, 0.7f, 0.6f, 0.0f}};
        for (const bool doorsBlock : {true, false}) {
            CutRow d;
            d.Cut(5, 2, kCutUnknown, 0);
            d.Place(pane, doorsBlock);
            Check(d.b.g.kinds[kCutWindow] == 2 && d.b.g.kinds[kCutUnknown] == 0 && d.b.g.paneSized == 2 && d.b.g.doorCuts.empty(), "an unknown cut with a pane over its cells counts as a window");
            const GridOpening& o = d.b.g.openings[0];
            Check(o.kind == kCutWindow && std::fabs(o.sill - 0.9f) < 1e-3f && std::fabs(o.head[0] - 2.1f) < 1e-3f && std::fabs(o.u0 - 0.2f) < 1e-3f, "with its pane's shape");
            Check(Glass(d.At(5.6f)) && Glass(d.At(6.4f)) && d.At(5.1f) < 0.05f && d.At(6.4f, 0.7f) < 0.05f, "light through its glass only");
            Check(d.Same(pane) && !d.Same({}), "the grid stays while its lights do");
        }
        CutRow late; // its lights come after the grid was built: the look at the kept cuts sees them
        late.Cut(5, 2, kCutUnknown, 0);
        late.Place({}, false);
        Check(late.b.g.kinds[kCutUnknown] == 2 && late.b.g.doorCuts.size() == 2 && late.Same({}) && !late.Same(pane), "a pane found later makes the grid built again, doors open too");
        CutRow plain; // no glass: as before
        plain.Cut(5, 2, kCutUnknown, 0);
        plain.Place({{4.4f, 1.5f, 4.05f, 0.7f, 0.5f, 0.0f}});
        Check(plain.glazed.empty() && plain.b.g.cutsClosed == 2 && plain.At(5.5f) == 0.0f, "an unknown cut beside another object's pane stays shut");
        // the camera closes it: marked as a window by the grid (MarkPaneWindows), its close only marks it; deleted, it goes
        std::unordered_map<uint32_t, CutRec> edges;
        CutRec u;
        ApplyCutPost(edges, CutRow::Key(5), true, u);
        Check(ApplyCutPost(edges, CutRow::Key(5), false, CutRec{}) == 2, "an unknown cut's close keeps the hold");
        edges[CutRow::Key(5)].pane = 1;
        Check(ApplyCutPost(edges, CutRow::Key(5), false, CutRec{}) == 0 && edges[CutRow::Key(5)].closed == 1, "one known as a window is only marked closed");
        CutRow hid, gone;
        hid.cuts.assign(edges.begin(), edges.end()), gone.cuts = hid.cuts;
        const auto kept = hid.Place({{5.5f, 1.5f, 4.05f, 0.4f, 0.6f, 0.0f}}), left = gone.Place({});
        Check(kept.empty() && Glass(hid.At(5.5f)), "camera-closed with its light: still a window");
        Check(left.size() == 1 && gone.b.g.openings.empty() && gone.At(5.5f) == 0.0f, "its light gone too: left out");
        Check(ApplyCutPost(edges, CutRow::Key(5), true, u) == 0 && edges[CutRow::Key(5)].pane == 1 && !edges[CutRow::Key(5)].closed, "posted again the same: no new generation, the mark kept");
    }
}

// Window lights found late change what the same cuts let through: the story is sent, and the lot's geometry key must follow, or
// its room 0 counts as up to date (OutdoorDelta::UpToDate) and is never solved again
void GlassKeyChecks() {
    const std::pair<uint64_t, int> at{7, 0}, up{7, 1};
    CutRec door;
    door.kind = kCutDoor;
    for (const auto& key : {at, up}) g_cuts[key].gen = 1, g_cuts[key].edges[CutRow::Key(5)] = door;
    const uint64_t before = StoryCutsContent(7, 0), above = StoryCutsContent(7, 1);
    g_cuts[at].gen = 2;
    Check(StoryCutsContent(7, 0) == before, "the same cuts posted again: the same geometry key");
    SendCutsLocked(at, 100);
    const uint64_t found = StoryCutsContent(7, 0);
    Check(found != before && StoryCutsContent(7, 0) == found, "window lights found: another geometry key, once");
    Check(StoryCutsContent(7, 1) == above, "the story above keeps its own part");
    Check(g_cutDirty.size() == 1 && g_cutRoomZero.size() == 1 && g_cutRoomZero[0] == at, "the story is sent, its room 0 too");
    SendCutsLocked(at, 200);
    Check(StoryCutsContent(7, 0) != found && g_cutDirty.size() == 1 && std::get<2>(g_cutDirty[0]) == 200 && g_cutRoomZero.size() == 1, "found again before it went: one send, the key follows");
    SendCutsLocked({9, 0}, 200);
    Check(!g_cuts.count({9, 0}) && StoryCutsContent(9, 0) == 0, "a story with no cuts noted gets none");
}

// A colonnade on a foundation (13/10 in game): story 1 stands on the foundation's top (0.74), a garden post on the terrain
// (story 0) in front of an arch, its head at 1.29. Story 0's grid holds the foundation's side under the colonnade's wall,
// capped at the floor of story 1 beside it (CapLowerWalls does it in the build); uncapped it was 3 m tall and hid every
// point inside. The story above's walls drawn down past its floor are not walls of the story below (GridEdgePass's floor).
void FoundationChecks() {
    Builder s1(12, 12), s0(12, 12);
    s1.Room(4, 4, 8, 8, 48, true);
    for (int x = 4; x < 8; x++) {
        const int32_t e = s1.Wall(true, x, 4);
        s1.Wall(true, x, 8);
        if (x == 5) s1.Open(e, kCutArch, 0.0f, 2.4f, 0.03f, 1.0f);
        if (x == 6) s1.Open(e, kCutArch, 0.0f, 2.4f, 0.0f, 0.97f);
    }
    for (int z = 4; z < 8; z++) s1.Wall(false, 4, z), s1.Wall(false, 8, z);
    for (GridEdge& e : s1.g.edges) e.foot = e.base = 0.74f, e.topL = e.topM = e.topR = 3.74f;
    s1.g.minFoot = 0.74f;
    for (int x = 4; x < 8; x++) s0.Wall(true, x, 4); // the foundation's side under the arcade's front
    const float L[3] = {6.0f, 1.29f, 1.5f};
    const auto inside = [&](float x, float y, float z) {
        const float P[3] = {x, y, z};
        GridWhy w{};
        return GridPassImpl(s1.g, L, P, w) * GridPassImpl(s0.g, L, P, w);
    };
    Check(inside(6.0f, 0.74f, 6.5f) == 0.0f, "an uncapped foundation side hides the floor inside (the bug)");
    for (GridEdge& e : s0.g.edges) e.topL = e.topM = e.topR = 0.74f; // capped at story 1's floor beside it
    Check(inside(6.0f, 0.74f, 6.5f) >= 0.99f, "capped: the post lights the floor inside through the arch");
    Check(inside(6.2f, 1.5f, 7.95f) >= 0.99f, "and the back wall");
    Check(inside(4.3f, 0.74f, 5.0f) == 0.0f, "but not the floor behind the solid cell beside the arch");
    Check(inside(6.0f, 0.2f, 4.5f) == 0.0f, "a ray crossing the side under the foundation's top stays dark");
    float seen = 0.0f;
    YardOutline o;
    std::vector<RoofedDoor> doors;
    RoofedDoors(s1.g, 48, nullptr, 0, o, doors);
    for (const RoofedDoor& d : doors) seen = std::max(seen, DoorSeen(s1.g, nullptr, L, d, &s0.g));
    Check(doors.size() == 2 && seen >= 0.99f, "the post of the story below sees the arch past the capped side");
    // the story above: a wall over the arch whose drawn foot reached down to story 1's floor (0.74, under its own 3.74)
    Builder s2(12, 12);
    for (int x = 4; x < 8; x++) s2.Wall(true, x, 4);
    for (GridEdge& e : s2.g.edges) e.foot = 0.74f, e.base = 3.74f, e.topL = e.topM = e.topR = 6.74f;
    s2.g.minFoot = 0.74f, s2.g.plane = 3.74f;
    const float A[3] = {6.0f, 2.0f, 1.0f}, B[3] = {6.0f, 2.0f, 6.0f};
    GridWhy w{};
    Check(GridPassImpl(s2.g, A, B, w) == 0.0f, "the story above's wall drawn down past its floor: hit without its floor");
    Check(GridPassImpl(s2.g, A, B, w, s2.g.plane) >= 0.99f, "with its floor: no wall of the story above below it");
    float viaUp = 0.0f;
    for (const RoofedDoor& d : doors) viaUp = std::max(viaUp, DoorSeen(s1.g, &s2.g, L, d, &s0.g));
    Check(viaUp >= 0.99f, "the door test asks the story above only above its floor");
}

// Indoor light through openings: a lit lamp of the roofed room 48 shines out through its arch onto room 0, into the roofed
// room 49 through an arch between them, never through a closed door, a solid wall or a second opening in a row
void InnerChecks() {
    Builder b(12, 12);
    b.Colonnade(true); // room 48 on x 4..7, z 4..7, the arch on its -z wall at x = 5, 6
    std::vector<InnerDoor> out;
    InnerDoors(b.g, 0, nullptr, 0, out, 256);
    Check(out.size() == 2 && out[0].from == 48 && out[1].from == 48, "room 0 sees the arch's two cells into room 48");
    std::vector<InnerDoor> none;
    InnerDoors(b.g, 48, nullptr, 0, none, 256);
    Check(none.empty(), "room 48 has no opening into another roofed room (room 0 is not one)");
    const float lamp[3] = {6.0f, 2.2f, 6.0f}; // a ceiling lamp inside
    float seen = 0.0f;
    for (const InnerDoor& d : out) seen = std::max(seen, DoorSeen(b.g, nullptr, lamp, d.d));
    Check(seen >= 0.99f, "the lamp inside sees the arch's hole");
    Check(Pass(b.g, 6.0f, 2.2f, 6.0f, 6.0f, 0.0f, 1.5f) >= 0.99f, "it lights the ground outside the arch");
    Check(Pass(b.g, 6.0f, 2.2f, 6.0f, 2.0f, 0.0f, 6.0f) == 0.0f, "not the ground beside the room (its side wall)");
    Check(Pass(b.g, 6.0f, 2.2f, 6.0f, 6.0f, 0.0f, 10.0f) == 0.0f, "nor behind it (its back wall)");
    Check(Pass(b.g, 6.0f, 2.2f, 6.0f, 2.25f, 0.5f, 1.0f) == 0.0f, "nor through the solid cell beside the arch");
    Check(InnerSig(b.g, out) != 0 && InnerSig(b.g, none) == 0, "openings give a signature, none gives 0");
    {
        // the same openings with other holes (a window sized by its panes after the first gather): another signature
        const uint64_t before = InnerSig(b.g, out);
        GridOpening& hole = b.g.openings[0];
        const float head = hole.head[2];
        hole.head[2] = head + 0.004f;
        const uint64_t noise = InnerSig(b.g, out);
        hole.head[2] = head - 0.3f;
        const uint64_t moved = InnerSig(b.g, out);
        hole.head[2] = head;
        Check(noise == before && moved != before && InnerSig(b.g, out) == before, "the signature follows an opening's hole, in 1 cm steps");
    }
    // a closed door instead of the arch (doors block light): nothing to see, nothing taken
    {
        DoorRule d(kCutDoor, kCutDoor, true);
        std::vector<InnerDoor> shut;
        InnerDoors(d.b.g, 0, nullptr, 0, shut, 256);
        Check(shut.empty(), "a closed door is no opening for the lamp inside");
        DoorRule o(kCutDoor, kCutDoor, false);
        std::vector<InnerDoor> open;
        InnerDoors(o.b.g, 0, nullptr, 0, open, 256);
        Check(open.size() == 2, "doors open when they do not block light");
    }
    // room to room: room 49 (roofed) on z 0..3 in front of the arch, room 50 (roofed) on z 8..11 behind room 48's back wall,
    // which has an arch at x = 6 too
    Builder r(12, 12);
    r.Colonnade(true);
    r.Room(4, 0, 8, 4, 49, true);
    r.Room(4, 8, 8, 12, 50, true);
    r.Open(GridZL(r.g, 6, 8), kCutArch, 0.0f, 2.4f, 0.03f, 0.97f);
    std::vector<InnerDoor> into49, into48;
    InnerDoors(r.g, 49, nullptr, 0, into49, 256);
    InnerDoors(r.g, 48, nullptr, 0, into48, 256);
    Check(into49.size() == 2 && std::all_of(into49.begin(), into49.end(), [](const InnerDoor& d) { return d.from == 48; }),
          "room 49 takes room 48's lamps through the arch between them, not room 50's (two openings in a row)");
    Check(into48.size() == 3, "room 48 sees both neighbours: 2 cells into 49, 1 into 50");
    Check(Pass(r.g, 6.0f, 2.2f, 6.0f, 6.0f, 0.0f, 2.0f) >= 0.99f, "the lamp of room 48 lights the floor of room 49 through the arch");
    Check(Pass(r.g, 4.5f, 2.2f, 6.0f, 4.5f, 0.0f, 2.0f) == 0.0f, "not behind the solid cell beside it");
    const int roofless[1] = {49};
    std::vector<InnerDoor> yard;
    InnerDoors(r.g, 49, roofless, 1, yard, 256);
    Check(yard.size() == 2, "a roofless room 49 takes them too (light shining out into a yard)");
    std::vector<InnerDoor> fromYard;
    InnerDoors(r.g, 48, roofless, 1, fromYard, 256);
    Check(fromYard.size() == 1 && fromYard[0].from == 50, "a roofless room's lamps are no indoor lamps (only room 50's)");
    std::vector<InnerDoor> capped;
    InnerDoors(r.g, 48, nullptr, 0, capped, 1);
    Check(capped.size() == 1, "at most `max` openings");
}

// A neighbour that lost a lifted lamp (13/10 in game: room 56 gathered while the lamp of room 1 was lifted and stayed dark
// after it was put down): it gathers again until the lamp is back, a bounded number of times
void InnerRetryChecks() {
    using namespace InnerRetry;
    Check(Lost({1, 2}, {2}) == std::vector<int>{1} && Lost({}, {}).empty() && Lost({3, 3}, {}) == std::vector<int>{3}, "retry: the sources a gather lost");
    List l;
    const Key k{0x1000, 4, 56};
    uint32_t t = 0xFFFFF000u; // (across the tick counter's wrap)
    Check(l.Gathered(k, {1}, t) == kDelayMs[0] && l.Has(k), "retry: a gather that lost room 1's lamp gathers again soon");
    Check(l.TakeDue(t + kDelayMs[0] - 1).empty(), "retry: not before its time");
    std::vector<Entry> due = l.TakeDue(t + kDelayMs[0]);
    Check(due.size() == 1 && due[0].key == k && due[0].tries == 1 && due[0].lost == std::vector<int>{1}, "retry: sent at its time, once");
    Check(l.TakeDue(t + kDelayMs[0] + 10).empty(), "retry: not sent twice");
    // the lamp put down: the retry's gather takes it, nothing waits any more
    Check(l.Gathered(k, {}, t + 900) == 0 && !l.Has(k), "retry: the lamp back, the room is done");
    // a lamp held long: every retry's gather loses it again, until the tries are spent
    List h;
    uint32_t now = 1000;
    uint32_t d = h.Gathered(k, {1}, now);
    int sent = 0;
    while (d && sent < 10) {
        now += d;
        if (h.TakeDue(now).size() == 1) sent++;
        now += 5; // (its gather a little after the send)
        d = h.Gathered(k, {1}, now);
    }
    Check(sent == kTries && !h.Has(k), "retry: a lamp that never comes back costs kTries gathers, then the room is forgotten");
    // a gather sent by something else before the retry's time, with the lamp back: the retry is cancelled
    List c;
    c.Gathered(k, {1}, 0);
    Check(c.Gathered(k, {}, 100) == 0 && c.TakeDue(5000).empty(), "retry: cancelled when the room took its lamps back meanwhile");
    // a sent retry whose room never gathers again (the room went away) is dropped; the list stays bounded
    List g;
    g.Gathered(k, {1}, 0);
    g.TakeDue(kDelayMs[0]);
    g.TakeDue(kDelayMs[0] + kForgetMs);
    Check(!g.Has(k), "retry: a room that never gathers again is dropped");
    List b;
    for (int i = 0; i < 300; i++) b.Gathered(Key{0x1000, 0, i}, {1}, 0);
    Check(b.Size() == kMax, "retry: at most kMax rooms wait");
}

// The columns inside an arcade take a garden post through its arches by the outdoor objects' per-pixel law (13/10 in game:
// they were almost white, the ground footprint's boost, while the columns facing the post took the reach law). The rig's
// colour at its centre (LampReach::PixelLaw, ObjectLampColourAt) against the per-pixel shader's steps at the same point
// (AppendLampLaw, step by step), and against the boost the record had.
void OpeningLawChecks() {
    const float w = 85.0f, entries = 2.0f; // the 12/10 garden post: range 42.5 x intensity 2, a story-0 lot lamp
    float r0, R;
    LampReach::Radii(w, r0, R);
    float worst = 0.0f, wall = 0.0f, boostOver = 1e9f;
    for (float d = 1.0f; d <= 14.0f; d += 0.25f) {
        const float d2 = d * d;
        // the shader: q = d^2 / R^2, sat(1 - q^2)^2, 1/d^2, r0^2/d^2 x that, min 1, x 1/d^2, x the colour row's Gain
        const float q = d2 / (R * R), win = std::clamp(1.0f - q * q, 0.0f, 1.0f), share = std::min(r0 * r0 / d2 * win * win, 1.0f);
        const float shader = share / d2 * LampReach::Gain(w, entries);
        const float rig = LampReach::PixelLaw(d2, w, entries);
        worst = std::max(worst, std::fabs(rig - shader) / shader);
        // the outdoor wall texel's law (LampReach::Share), beyond r0 where both are defined the same
        if (d > r0) wall = std::max(wall, std::fabs(rig - LampReach::Gain(w, entries) * LampReach::Share(d, r0, R) / d2) / rig);
        // the boost the record had: the lamp's colour x intensity x the object strength 0.75 x (1 - d^2 / 25^2)^2 (half its bounds,
        // about 25 m), against the law x the walls' scale 0.3 at the defaults, 6 to 10 m from the post (the inner columns)
        if (d >= 6.0f && d <= 10.0f) {
            const float b = 1.0f - d2 / (25.0f * 25.0f);
            boostOver = std::min(boostOver, 0.75f * b * b / std::min(rig * 0.3f, 1.0f)); // the walls' scale 0.3 at the defaults
        }
    }
    std::printf("opening lamp law: rig vs shader %.2g, vs the wall law beyond r0 %.2g, the old boost at 6-10 m at least %.1fx the law\n", worst, wall, boostOver);
    Check(worst < 1e-5f, "opening law: a rig through an arch takes the per-pixel lamps' law at its centre (inner = outer column)");
    Check(wall < 0.03f, "opening law: the same law as the outdoor wall texels behind the columns");
    Check(boostOver > 3.0f, "opening law: the old boost was far brighter than the law (the near-white columns)");
    Check(LampReach::FirstLaw(0.0f, 8.0f) == 1.0f && LampReach::FirstLaw(64.0f, 8.0f) == 0.0f, "opening law: the first law's ends");
    // 14/10 in game (F7): a column inside an arcade, behind the arch from the garden post, drew black. Its record, the law at
    // its centre x the walls' scale 0.3, fell under the rig test's cut ([0x01158D60] = 0.1 for a rig with +8 clear, read from
    // TS3W.exe), so the game dropped the lamp; every distance where the law still gives a visible level is kept now
    {
        const float cut = 0.1f, warm = 0.2f; // (the luminance of a dim warm colour per unit of the law)
        float firstDropped = -1.0f, lastVisible = -1.0f;
        bool allKept = true;
        for (float d = 1.0f; d <= 20.0f; d += 0.25f) {
            const float luma = std::min(LampReach::PixelLaw(d * d, w, entries) * 0.3f, 1.0f) * warm;
            if (luma < RigCut::kMinLuma) continue;
            lastVisible = d;
            if (!RigCut::GameKeeps(luma, cut) && firstDropped < 0.0f) firstDropped = d;
            allKept = allKept && RigCut::GameKeeps(RigCut::KeptLuma(luma, cut), cut);
        }
        std::printf("rig cut: the game dropped the lamp from %.2f m, its light stays visible to %.2f m\n", firstDropped, lastVisible);
        Check(firstDropped > 0.0f && firstDropped < lastVisible, "rig cut: the game dropped a lamp whose light was still visible");
        Check(allKept, "rig cut: kept now wherever its light is visible");
        Check(RigCut::KeptLuma(0.5f, cut) == 0.5f && RigCut::KeptLuma(0.001f, cut) == 0.001f && RigCut::KeptLuma(std::nanf(""), cut) != cut &&
                  RigCut::KeptLuma(0.05f, 0.0f) == 0.05f && RigCut::KeptLuma(0.005f, 0.01f) == 0.01f,
              "rig cut: a record over the cut, one with no visible light, NaN and an unreadable cut stay as they are; the 0.01 cut too");
        // Smooth lamp light on Sims: a Sim walking up to a lamp; its light (rec[4..6]) rises with no step and never above the
        // game's, and it is the game's from the cut on
        float prev = 0.0f, worstStep = 0.0f;
        bool noBrighter = true, gameOver = true, keptUnder = true;
        for (float l = 0.0f; l <= 0.3f; l += 0.0005f) {
            float rec[11] = {};
            rec[4] = rec[5] = rec[6] = l, rec[10] = l; // (grey: luminance = the channel)
            const bool smoothed = RigCut::SmoothUnderCut(rec, cut);
            const float shown = RigCut::GameKeeps(rec[10], cut) ? rec[4] : 0.0f;
            noBrighter = noBrighter && shown <= l + 1e-6f;
            gameOver = gameOver && (l < cut || (!smoothed && shown == l));
            keptUnder = keptUnder && (l < RigCut::kMinLuma || shown > 0.0f);
            worstStep = std::max(worstStep, shown - prev);
            prev = shown;
        }
        std::printf("smooth Sim light: largest step %.4f as the lamp nears (the game's: %.2f)\n", worstStep, cut);
        Check(worstStep < 0.002f, "smooth Sim light: a lamp comes on with no step at the cut");
        Check(noBrighter && gameOver && keptUnder, "smooth Sim light: never over the lamp's own record, the game's own over the cut, kept under it");
        float nan[11] = {};
        nan[10] = std::nanf("");
        float zero[11] = {};
        Check(!RigCut::SmoothUnderCut(nan, cut) && !RigCut::SmoothUnderCut(zero, cut) && zero[4] == 0.0f, "smooth Sim light: NaN and a zeroed record stay as they are");
        // The slot sort reads rec[10]: kept lamps under the cut still rank by their own luminance, all under a lamp over the cut
        bool ranked = true;
        float prevRank = 0.0f;
        for (float l = RigCut::kMinLuma; l < cut; l += 0.0005f) {
            float rec[11] = {};
            rec[10] = l;
            RigCut::SmoothUnderCut(rec, cut);
            ranked = ranked && rec[10] > prevRank && RigCut::GameKeeps(rec[10], cut) && rec[10] < cut * 1.0001f + 1e-6f;
            prevRank = rec[10];
        }
        Check(ranked, "smooth Sim light: kept lamps under the cut keep their luminance order for the slots");
    }
}

// A lamp shining out of a roofed room keeps the room's normalisation (13/10 in game: the balcony floor outside a window took
// half the light of the room's own floor at the same distance): the game scales an indoor room's sum by room+0x160 and an
// outdoor room's by nothing
void InnerNormChecks() {
    using InnerLight::NormScale;
    Check(NormScale(2.0f, 7.0f, true) == 2.0f, "inner norm: an outdoor floor takes the source room's factor");
    Check(NormScale(2.0f, 2.0f, false) == 1.0f && NormScale(2.0f, 1.0f, false) == 2.0f, "inner norm: an indoor neighbour divides by its own");
    // the same lamp, the same distance: the room's own floor (raw x its factor) and the floor outside (raw x the scale) match
    const float raw = 0.3f, srcNorm = 2.4f;
    Check(std::fabs(raw * srcNorm - raw * NormScale(srcNorm, 1.0f, true)) < 1e-6f, "inner norm: both sides of the window equal");
    Check(NormScale(std::nanf(""), 1.0f, true) == 1.0f && NormScale(1e9f, 1.0f, true) == 1.0f && NormScale(0.0f, 1.0f, true) == 1.0f, "inner norm: unreadable factors count as 1");
    Check(NormScale(50.0f, 0.05f, false) == 20.0f, "inner norm: bounded");
}

// The lamp's penumbra (penumbra.h, 2.12.4): a wall along z = 4 (cells x = 0..9) with a wide opening over cells 3..5 (jambs at
// x = 3.2 and 5.8, no rim between its cells), a lamp 3 m in front at the height of the points, the points d metres behind.
struct EdgeScan {
    float x10 = -1.0f, x90 = -1.0f, maxStep = 0.0f, lo = 1.0f, hi = 0.0f;
    bool rising = true;
    float Width() const { return x10 >= 0.0f && x90 >= 0.0f ? x90 - x10 : -1.0f; }
};
template <class F> EdgeScan ScanEdge(F pass, float x0, float x1, float step) {
    EdgeScan e;
    float prev = pass(x0);
    for (float x = x0 + step; x <= x1; x += step) {
        const float p = pass(x);
        e.maxStep = std::max(e.maxStep, std::fabs(p - prev));
        if (p < prev - 1e-5f) e.rising = false;
        if (e.x10 < 0.0f && p >= 0.1f) e.x10 = x;
        if (e.x90 < 0.0f && p >= 0.9f) e.x90 = x;
        e.lo = std::min(e.lo, p), e.hi = std::max(e.hi, p);
        prev = p;
    }
    return e;
}
void PenumbraChecks() {
    // the curve: the narrowest rim is the old 4 cm ramp, bit for bit
    float worst = 0.0f;
    for (float x = -0.05f; x <= 0.05f; x += 0.0005f) worst = std::max(worst, std::fabs(Penumbra::Cover(x, Penumbra::kMinHalf) - WallOpenings::Ramp(x)));
    Check(worst < 1e-6f, "penumbra: the narrowest rim is the old 4 cm ramp");
    Check(Penumbra::Half(Penumbra::kMinRadius, 0.0f) == Penumbra::kMinHalf && Penumbra::Half(Penumbra::kMinRadius, 0.7f) == Penumbra::kMinHalf,
          "penumbra: the smallest lamp keeps the old rim everywhere");
    Check(std::fabs(Penumbra::Half(0.15f, 0.5f) - 0.075f) < 1e-6f && Penumbra::Half(0.15f, 1.0f) == Penumbra::kMinHalf, "penumbra: R (1 - t), sharp at the edge");
    Check(std::fabs(Penumbra::Weight(0.3f, 0.1f, 0.0f, 0.3f) + Penumbra::Weight(0.3f, 0.1f, 0.3f, 1.0f) - Penumbra::Weight(0.3f, 0.1f, 0.0f, 1.0f)) < 1e-6f,
          "penumbra: stretches side by side add up");

    Builder b(12, 12);
    for (int x = 0; x < 10; x++) {
        const int32_t s = b.Wall(true, x, 4);
        if (x == 3) b.Open(s, kCutArch, 0.0f, 2.4f, 0.2f, 1.0f);
        if (x == 4) b.Open(s, kCutArch, 0.0f, 2.4f, 0.0f, 1.0f);
        if (x == 5) b.Open(s, kCutArch, 0.0f, 2.4f, 0.0f, 0.8f);
    }
    b.g.xf = Identity();
    const float lx = 4.5f, ly = 1.2f, lz = 1.0f;
    const auto grid = [&](float d) { return [&, d](float x) { return Pass(b.g, lx, ly, lz, x, ly, 4.0f + d); }; };
    const auto edgeAt = [&](float jamb, float d) { return lx + (jamb - lx) * (3.0f + d) / 3.0f; }; // the jamb's shadow on z = 4 + d
    Penumbra::SetRadius(0.15f);
    float w[4];
    const float ds[4] = {0.05f, 1.0f, 2.0f, 4.0f};
    bool rising = true;
    for (int i = 0; i < 4; i++) {
        const float e = edgeAt(3.2f, ds[i]);
        const EdgeScan sc = ScanEdge(grid(ds[i]), e - 0.6f, e + 0.6f, 0.001f);
        w[i] = sc.Width();
        rising = rising && sc.rising && sc.lo == 0.0f && sc.hi >= 0.999f;
    }
    std::printf("penumbra widths (10-90%%) behind the jamb at d = 0.05, 1, 2, 4 m: %.3f %.3f %.3f %.3f\n", w[0], w[1], w[2], w[3]);
    Check(rising, "penumbra: the light rises monotonically across the jamb's shadow, from dark to lit");
    Check(w[0] > 0.0f && w[0] < 0.035f, "penumbra: sharp right behind the jamb (the 4 cm rim)");
    Check(w[2] / w[1] > 1.7f && w[2] / w[1] < 2.3f && w[3] / w[2] > 1.7f && w[3] / w[2] < 2.3f, "penumbra: its width grows linearly with the distance behind the jamb");
    Check(std::fabs(w[3] - 0.066f * 4.0f) < 0.05f, "penumbra: width = 2 R d / (lamp to wall) x 0.6 (10-90%) x the slant");
    // continuity: a wide lamp, the whole stretch behind the opening and the walls beside it, no step anywhere
    Penumbra::SetRadius(0.5f);
    {
        const EdgeScan sc = ScanEdge(grid(4.0f), 0.5f, 4.5f, 0.002f);
        Check(sc.maxStep < 0.01f && sc.rising, "penumbra: no seam where the spot spans the solid cell and the opening's cell");
        float minOpen = 1.0f;
        for (float x = edgeAt(3.2f, 2.0f) + 0.5f; x < edgeAt(5.8f, 2.0f) - 0.5f; x += 0.002f) minOpen = std::min(minOpen, grid(2.0f)(x));
        Check(minOpen >= 0.999f, "penumbra: no dark line at the seams between the opening's cells");
    }
    // the outside walls' copy of the same wall takes the same penumbra
    {
        StoryWallCopy c;
        c.segs.push_back(WallSeg{0.0f, 4.0f, 10.0f, 4.0f, 0.0f, 3.0f});
        FillWallPatches(b.g, c);
        float diff = 0.0f;
        for (float r : {0.15f, 0.5f}) {
            Penumbra::SetRadius(r);
            for (float x = 2.0f; x < 8.0f; x += 0.005f) diff = std::max(diff, std::fabs(SegShare(c, 0, lx, ly, lz, x, ly, 6.0f) - grid(2.0f)(x)));
        }
        Check(diff < 0.03f, "penumbra: the outside walls' copy matches the grid walk");
        Penumbra::SetRadius(0.15f);
        const EdgeScan sc = ScanEdge([&](float x) { return SegShare(c, 0, lx, ly, lz, x, ly, 7.0f); }, 1.5f, 4.0f, 0.001f);
        Check(sc.rising && sc.maxStep < 0.02f, "penumbra: the copy's light rises smoothly across the jamb");
    }
    // a wall's free end softens too; a closed corner never leaks
    {
        Builder f(12, 12);
        for (int x = 0; x < 3; x++) f.Wall(true, x, 4);
        Penumbra::SetRadius(0.15f);
        const auto end = [&](float d) { return [&, d](float x) { return Pass(f.g, lx, ly, lz, x, ly, 4.0f + d); }; };
        const float e1 = edgeAt(3.0f, 1.0f), e4 = edgeAt(3.0f, 4.0f);
        const EdgeScan s1 = ScanEdge(end(1.0f), e1 - 0.6f, e1 + 0.6f, 0.001f), s4 = ScanEdge(end(4.0f), e4 - 0.6f, e4 + 0.6f, 0.001f);
        Check(s1.rising && s4.rising && s4.Width() > 1.7f * s1.Width(), "penumbra: a wall's free end casts a soft edge, wider farther behind");
        Check(end(4.0f)(e4 - 0.02f) > 0.05f && end(4.0f)(e4 + 0.02f) < 0.95f, "penumbra: the free end's spot straddles its shadow line");
        Builder c(12, 12);
        c.Colonnade(false);
        Penumbra::SetRadius(0.5f);
        float leak = 0.0f;
        for (float v = 2.0f; v <= 10.0f; v += 0.01f) {
            leak = std::max(leak, Pass(c.g, 6.0f, 1.5f, 6.0f, v, 1.0f, 3.0f));
            leak = std::max(leak, Pass(c.g, 6.0f, 1.5f, 6.0f, 3.0f, 1.0f, v));
            leak = std::max(leak, Pass(c.g, 6.0f, 1.5f, 6.0f, v, 1.0f, 9.0f));
            leak = std::max(leak, Pass(c.g, 6.0f, 1.5f, 6.0f, 9.0f, 1.0f, v));
        }
        Check(leak == 0.0f, "penumbra: a closed room's corners leak no light, however wide the lamp");
    }
    // a light map's texels: the edge is spread over 1.5 texels at the point even right behind the jamb
    {
        Penumbra::SetRadius(0.15f);
        t_mapAA = 0.75f * 0.25f; // class 2: 4 texels a metre
        const float e = edgeAt(3.2f, 0.3f);
        const EdgeScan sc = ScanEdge(grid(0.3f), e - 0.6f, e + 0.6f, 0.001f);
        t_mapAA = 0.0f;
        Check(sc.rising && sc.Width() > 0.2f, "penumbra: on a light map the edge spans 1.5 texels (no texel stairs)");
    }
    Penumbra::SetRadius(Penumbra::kDefaultRadius);
}

// The lot ground shade's soft edges (ground_lamp_shadow.h, Grid::soft; 14/10: its edges on grass stepped with the mask's 4
// texels a metre): two walls in a row along z = 5 (x 0..3 and 3..6, a joint at x = 3, free ends at 0 and 6), 3 m tall, a
// lamp 2 m high at (3, 2); the ground 3 m behind the wall
void GroundSoftChecks() {
    using namespace GroundShadow;
    std::vector<Wall> walls = {Wall{0.0f, 5.0f, 3.0f, 5.0f, 0.0f, 3.0f}, Wall{3.0f, 5.0f, 6.0f, 5.0f, 0.0f, 3.0f}};
    MarkFreeEnds(walls);
    Check(walls[0].free0 && !walls[0].free1 && !walls[1].free0 && walls[1].free1, "ground soft: free ends and the joint found");
    const Lamp L{3.0f, 2.0f, 2.0f, 1.0f};
    Penumbra::SetRadius(0.15f);
    const auto vis = [&](float x, float z, bool soft) {
        float v = 1.0f;
        for (const Wall& w : walls) v *= std::max(Pass(L, x, 0.0f, z, w, nullptr, soft), 0.0f);
        return v;
    };
    // the free end's shadow line on z = 8: from the lamp through (6, 5): x = 3 + 3 x 6 / 3 = 9
    const EdgeScan hard = ScanEdge([&](float x) { return vis(x, 8.0f, false); }, 8.0f, 10.0f, 0.001f);
    const EdgeScan soft = ScanEdge([&](float x) { return vis(x, 8.0f, true); }, 8.0f, 10.0f, 0.001f);
    std::printf("ground soft: the free end's edge 3 m behind the wall: hard %.3f m, soft %.3f m (10-90%%)\n", hard.Width(), soft.Width());
    Check(hard.Width() >= 0.0f && hard.Width() < 0.01f, "ground soft: off, the edge stays hard (as before)");
    Check(soft.rising && soft.lo == 0.0f && soft.hi >= 0.999f && soft.maxStep < 0.01f, "ground soft: the light rises smoothly past the free end");
    Check(soft.Width() > 2.0f * kSoftAA * 0.6f, "ground soft: the edge spans at least the mask's 1.5 texels");
    Check(std::fabs(vis(9.0f, 8.0f, true) - 0.5f) < 0.1f, "ground soft: the shadow line lies at the middle of the penumbra");
    float joint = 0.0f, behind = 0.0f;
    for (float x = 0.5f; x <= 5.5f; x += 0.01f) behind = std::max(behind, vis(x, 5.6f, true));
    for (float z = 5.2f; z <= 12.0f; z += 0.01f) joint = std::max(joint, vis(3.0f, z, true));
    Check(joint == 0.0f && behind == 0.0f, "ground soft: no light through the joint, none right behind the wall");
    // the wall's top: a lamp above a low wall (1 m), the ground behind it near where the top's shadow ends
    std::vector<Wall> low = {Wall{-5.0f, 5.0f, 15.0f, 5.0f, 0.0f, 1.0f}};
    MarkFreeEnds(low);
    const Lamp hi{3.0f, 3.0f, 2.0f, 1.0f};
    const EdgeScan top = ScanEdge([&](float z) { return std::max(Pass(hi, 3.0f, 0.0f, z, low[0], nullptr, true), 0.0f); }, 5.1f, 9.0f, 0.001f);
    Check(top.rising && top.maxStep < 0.01f && top.Width() > 0.1f, "ground soft: the shadow of a low wall's top ends softly");
    // the job: soft off gives the mask it gave before (the same Pass), on fills a whole mask without NaN
    Grid g;
    g.w = g.h = 48;
    std::vector<Wall> jw = walls;
    for (bool s : {false, true}) {
        g.soft = s;
        ShadeJob job;
        job.Init(g, {Lamp{3.0f, 2.0f, 2.0f, 2.0f}}, jw);
        job.Step([] { return true; });
        int dark = 0;
        for (uint8_t v : job.Result()) dark += v < 128;
        Check(job.Done() && job.Result().size() == 48u * 48u && dark > 20, s ? "ground soft: the soft mask builds" : "ground soft: the hard mask builds");
    }
    Penumbra::SetRadius(Penumbra::kDefaultRadius);
}

// The ground light (atlas) on fence tops and outdoor objects (ground_light_gate.h; 14/10, F8 20-50-03: a red post under an
// arcade's slab, head 54.2 m; the story-2 parapets over it, about 57.7 m, beside indoor lamps at 59.1 m shining out of the
// house, took the post's ground pool on their tops)
void GroundGateChecks() {
    using namespace GroundLightGate;
    const float lotGround = 16.7266541f, cornice = 26.85f;
    const float pool = GroundShadow::GroundPoolHeightGate(cornice, lotGround);
    Check(pool == 0.0f && pool * HeightGate(cornice, 25.58f) == pool * HeightGate(cornice, 28.58f),
          "captured cornice neighbours cannot receive different ground pools from their head lists");
    Check(GroundShadow::GroundPoolHeightGate(lotGround, lotGround) == 1.0f &&
          GroundShadow::GroundPoolHeightGate(lotGround + 0.75f, lotGround) == 1.0f,
          "ground objects and columns on a foundation retain their pool strength");
    Check(std::fabs(GroundShadow::GroundPoolHeightGate(lotGround + 1.125f, lotGround) - 0.5f) < 1e-5f,
          "ground pool fades continuously at the existing ground-height boundary");
    const float capturedGround = 16.7266541f, capturedRun = 22.7266846f;
    const float upperPool = GroundShadow::GroundPoolHeightGate(capturedRun, capturedGround);
    Check(upperPool == 0.0f && GroundShadow::StructureLampGain(upperPool, 0.30f) == 0.30f,
          "captured upper instanced trim matches the adjacent object's lamp gain without a ground pool");
    for (float y : {capturedGround, capturedGround + 0.75f, capturedGround + 1.0f})
        Check(GroundShadow::StructureLampGain(GroundShadow::GroundPoolHeightGate(y, capturedGround), 0.30f) == 1.0f,
              "ground runs and foundation stairs retain their fence lamp gain");
    Check(std::fabs(GroundShadow::StructureLampGain(0.5f, 0.30f) - 0.65f) < 1e-6f,
          "structure gain blends continuously across the ground-height band");
    Check(GroundShadow::StructureLampGain(upperPool, 1.0f) == 1.0f,
          "neutral architectural gain preserves elevated direct lamps");
    const float post[3] = {1034.0f, 54.2f, 1274.5f}, indoor[3] = {1036.0f, 59.1f, 1270.0f};
    const float parapetY = 57.7f, curbY = 52.9f, reach = 15.0f;
    // the old rule: every head around raised the gate
    float oldTop = -1e9f;
    NoteHead(oldTop, post[1], 0.0f, 2.0f, reach, true);
    NoteHead(oldTop, indoor[1], 2.0f, -2.5f, reach, true);
    Check(HeightGate(parapetY, oldTop) == 1.0f, "ground gate: an indoor lamp counted as an atlas lamp opens the parapet tops (the bug)");
    float top = -1e9f;
    NoteHead(top, post[1], 0.0f, 2.0f, reach, true);
    NoteHead(top, indoor[1], 2.0f, -2.5f, reach, false); // shining out of a house: not in the atlas
    Check(top == post[1], "ground gate: only the atlas lamps' heads count");
    Check(HeightGate(parapetY, top) == 0.0f, "ground gate: a parapet 3.5 m over the post's head takes none of its pool");
    Check(HeightGate(curbY, top) == 1.0f, "ground gate: a curb under the head keeps it all");
    Check(std::fabs(HeightGate(post[1] + 0.75f, top) - 0.5f) < 1e-5f, "ground gate: half way through the 1.5 m fade");
    float far = -1e9f;
    NoteHead(far, post[1], 20.0f, 0.0f, reach, true);
    Check(HeightGate(parapetY, far) == 1.0f, "ground gate: a lamp beyond reach notes no head (no lamp near: as before)");
    // the share past walls and slabs: a railing behind the arcade's slab (the post left out, v 0) takes none of the atlas
    Share slab;
    slab.Add(0.8f, 0.0f, true);
    Check(slab.Value() == 0.0f, "ground share: a group that sees no atlas lamp takes no ground light");
    Share half;
    half.Add(1.0f, 1.0f, true);
    half.Add(1.0f, 0.0f, true);
    half.Add(5.0f, 1.0f, false); // an indoor lamp shining out: not in the atlas, not in its share
    Check(std::fabs(half.Value() - 0.5f) < 1e-5f, "ground share: weighted by the atlas lamps only");
    Share none;
    Check(none.Value() == 1.0f, "ground share: no atlas lamp near keeps the atlas (the game's ground light)");
    Share edge;
    edge.Add(1.0f, 0.4f, true);
    Check(std::fabs(edge.Value() - 0.4f) < 1e-5f, "ground share: a slab's edge (penumbra) keeps its share");
}

// A lamp of a lower story taken by a room above through a stairwell (IndoorPassImpl, indoor_lamp_walls): the stretch from the
// bulb to where its ray crosses the floor above is walked on the lamp story's grid. Lamp room x 0..4, stair room x 4..8 with
// the opening over tiles x 5..6, z 1..2 (no ceiling there); wall x = 4 between them with an open passage in its cell z 0..1.
void StairwellChecks() {
    Builder b(10, 6);
    b.Room(0, 0, 4, 4, 8, true);
    b.Room(4, 0, 8, 4, 4, true);
    for (int z = 1; z < 3; z++)
        for (int x = 5; x < 7; x++) b.g.flags[static_cast<size_t>(z) * b.g.w + x] &= 0x0F; // the opening: no ceiling
    for (int z = 0; z < 4; z++) {
        const int32_t w = b.Wall(false, 4, z);
        if (z == 0) b.Open(w, kCutArch, 0.0f, 2.1f, 0.05f, 0.95f);
    }
    const auto hit = [&](float ax, float ay, float az, float bx, float by, float bz) {
        const float A[3] = {ax, ay, az}, B[3] = {bx, by, bz};
        return GridWallHitHard(b.g, A, B);
    };
    // red lamp of the neighbouring room, 0.8 m under the floor above, to the middle of the opening: crosses the wall at 2.66 m
    Check(hit(2.0f, 2.2f, 2.0f, 5.5f, 3.0f, 2.0f), "stairwell: a lamp behind the wall beside the opening is stopped");
    Check(hit(3.6f, 2.2f, 1.2f, 5.2f, 3.0f, 1.3f), "stairwell: also from right behind the wall");
    // the case the soft walk let through (a capture): the wall crossed 6 cm under its top, where the floor above begins
    Check(hit(3.4f, 2.2f, 2.0f, 4.05f, 3.0f, 2.0f), "stairwell: a ray crossing the wall just under its top is stopped");
    // the stair room's own lamp: nothing in the way, the light goes up
    Check(!hit(6.5f, 2.2f, 3.5f, 5.5f, 3.0f, 2.0f), "stairwell: a lamp of the room under the opening keeps its light");
    // through the passage at 1.44 m (head 2.1 m): the light goes on
    Check(!hit(3.0f, 1.0f, 0.5f, 7.5f, 3.0f, 0.5f), "stairwell: a ray through a real passage keeps its light");
    // the same passage, a ray over its head: stopped
    Check(hit(2.0f, 2.2f, 0.5f, 5.5f, 3.0f, 0.5f), "stairwell: a ray over the passage's head is stopped");
    // a full wall drawn 1 cm short of the floor above (a capture): a ray 4 mm under that floor is still stopped when the
    // stretch's end is on it (capY); without capY it would pass over the drawn top
    Builder s(10, 6);
    s.Room(0, 0, 8, 4, 4, true);
    for (int z = 0; z < 4; z++) {
        const int32_t w = s.Wall(false, 4, z);
        GridEdge& e = s.g.edges[static_cast<size_t>(w)];
        e.topL = e.topM = e.topR = 2.99f;
    }
    const float g0[3] = {0.0f, 2.2f, 2.0f}, g1[3] = {4.02f, 3.0f, 2.0f};
    Check(!GridWallHitHard(s.g, g0, g1), "stairwell: (the drawn top alone lets a ray 4 mm under the floor above over the wall)");
    Check(GridWallHitHard(s.g, g0, g1, 3.0f), "stairwell: a full wall counts up to the floor above: that ray is stopped");
    // a half wall (top 1 m): a ray over it keeps its light, one under its top is stopped
    Builder h(10, 6);
    h.Room(0, 0, 8, 4, 4, true);
    for (int z = 0; z < 4; z++) {
        const int32_t w = h.Wall(false, 4, z);
        GridEdge& e = h.g.edges[static_cast<size_t>(w)];
        e.topL = e.topM = e.topR = 1.0f, e.half = true;
    }
    const float o0[3] = {2.0f, 2.2f, 2.0f}, o1[3] = {5.5f, 3.0f, 2.0f}, u0[3] = {2.0f, 0.5f, 2.0f}, u1[3] = {5.5f, 0.6f, 2.0f};
    Check(!GridWallHitHard(h.g, o0, o1), "stairwell: a ray over a half wall keeps its light");
    Check(!GridWallHitHard(h.g, o0, o1, 3.0f), "stairwell: also with the floor above given (a half wall keeps its own top)");
    Check(GridWallHitHard(h.g, u0, u1), "stairwell: a ray under a half wall's top is stopped");
}

// A wall the slab stands on (hard_wall_tops): a lamp of the room beside a stairwell, 0.8 m under the slab, and a point of the
// stairwell's ceiling just past the wall (a capture: 6 to 36 % through the wall's soft top, the map texel's
// spread). Lamp room x 0..4 under a ceiling at 3 m; wall x = 4 drawn to 2.99 m; the stairwell tile beyond has no ceiling.
void HardTopChecks() {
    Builder b(10, 6);
    b.Room(0, 0, 4, 4, 3, true);
    b.Room(4, 0, 8, 4, 4, false);
    for (int z = 0; z < 4; z++) {
        GridEdge& e = b.g.edges[static_cast<size_t>(b.Wall(false, 4, z))];
        e.topL = e.topM = e.topR = 2.99f;
    }
    t_mapAA = 0.75f * 0.25f;
    g_hardWallTops.store(false);
    const float soft = Pass(b.g, 2.0f, 2.2f, 2.0f, 4.12f, 2.99f, 1.6f);
    g_hardWallTops.store(true);
    GridWhy why{};
    const float hard = Pass(b.g, 2.0f, 2.2f, 2.0f, 4.12f, 2.99f, 1.6f, &why);
    std::printf("hard tops: through the soft top %.3f, with the slab on the wall %.3f\n", soft, hard);
    Check(soft > 0.05f, "hard tops: the soft top lets the light through the slab's edge (reproduced)");
    Check(hard == 0.0f && why.wall, "hard tops: a full wall under the lamp side's ceiling stops it");
    // over a half wall the soft top stays; and a lamp in a roofless yard keeps the soft top of a full wall
    Builder h(10, 6);
    h.Room(0, 0, 4, 4, 3, true);
    h.Room(4, 0, 8, 4, 4, false);
    for (int z = 0; z < 4; z++) {
        GridEdge& e = h.g.edges[static_cast<size_t>(h.Wall(false, 4, z))];
        e.topL = e.topM = e.topR = 1.0f, e.half = true;
    }
    Check(Pass(h.g, 2.0f, 0.95f, 2.0f, 6.0f, 1.05f, 2.0f) > 0.0f, "hard tops: a half wall keeps its soft top");
    Builder y(10, 6);
    y.Room(0, 0, 4, 4, 3, false);
    for (int z = 0; z < 4; z++) {
        GridEdge& e = y.g.edges[static_cast<size_t>(y.Wall(false, 4, z))];
        e.topL = e.topM = e.topR = 2.99f;
    }
    Check(Pass(y.g, 2.0f, 2.2f, 2.0f, 4.12f, 2.99f, 1.6f) > 0.05f, "hard tops: from a roofless tile the soft top stays");
    g_hardWallTops.store(false);
    t_mapAA = 0.0f;
}

// An arch whose sill is the floor (a capture: the light map of the room past an arch fell 25 % at its line,
// only at the camera story's class, where the map texel's spread t_mapAA widens every rim): a lamp 2.2 m up, 2 m before
// the arch, and points of the floor just past it. Room x 0..4 and 4..8 roofed; wall x = 4 with an arch over all of z 1..3.
void FloorSillChecks() {
    Builder b(10, 6);
    b.Room(0, 0, 4, 6, 3, true);
    b.Room(4, 0, 8, 6, 4, true);
    for (int z = 0; z < 6; z++) {
        const int32_t w = b.Wall(false, 4, z);
        if (z == 1) b.Open(w, kCutArch, 0.0f, 2.4f, 0.03f, 1.0f);
        if (z == 2) b.Open(w, kCutArch, 0.0f, 2.4f, 0.0f, 0.97f);
    }
    t_mapAA = 0.75f * 0.25f; // class 2
    float worst = 1.0f;
    for (float x : {4.02f, 4.06f, 4.125f, 4.25f, 4.5f}) worst = std::min(worst, Pass(b.g, 2.0f, 2.2f, 2.0f, x, 0.0f, 2.0f));
    std::printf("floor sill: the floor just past the arch keeps at least %.3f of the lamp\n", worst);
    Check(worst >= 0.99f, "floor sill: light through an arch onto the floor right past it is not shaded by a sill at floor level");
    // the head and the jambs keep their soft rims
    const float head = Pass(b.g, 2.0f, 2.2f, 2.0f, 6.0f, 2.6f, 2.0f);
    Check(head < 0.99f, "floor sill: the head keeps its soft rim");
    const float jamb = Pass(b.g, 2.0f, 1.0f, 1.0f, 6.0f, 1.0f, 1.16f); // crosses the wall at z 1.08, 5 cm from the jamb
    Check(jamb > 0.0f && jamb < 1.0f, "floor sill: a jamb keeps its soft rim");
    // a window's sill above the floor stays soft
    Builder wdw(10, 6);
    wdw.Room(0, 0, 4, 6, 3, true);
    wdw.Room(4, 0, 8, 6, 4, true);
    for (int z = 0; z < 6; z++) {
        const int32_t w = wdw.Wall(false, 4, z);
        if (z == 2) wdw.Open(w, kCutWindow, 0.9f, 2.1f, 0.1f, 0.9f);
    }
    const float sill = Pass(wdw.g, 2.0f, 2.2f, 2.5f, 6.0f, -0.4f, 2.5f);
    Check(sill > 0.0f && sill < 1.0f, "floor sill: a window's raised sill keeps its soft rim");
    t_mapAA = 0.0f;
}

// The cone of a lamp's light through an arch onto the next room's floor (a capture: arch (4..6, 25), the green
// lamp 3 m behind it at 2.18 m, the floor map's 0.25 m texels): its edge from the jambs. Returns the largest step between
// texel centres 0.25 m apart across the edge, on the line 1 m and 2 m past the arch, at class 2 (t_mapAA).
float ArchConeStep(const Builder& b, float minSpread, bool print) {
    t_mapAA = 0.75f * 0.25f;
    t_gridMinSpread = minSpread;
    float worst = 0.0f;
    for (float past : {1.0f, 2.0f}) {
        float prev = -1.0f;
        char row[512] = {};
        size_t used = 0;
        for (int i = 0; i <= 24; i++) {
            const float z = -0.875f + 0.25f * static_cast<float>(i); // texel centres
            const float p = Pass(b.g, 1.0f, 2.18f, 2.0f, 4.0f + past, 0.0f, z);
            if (prev >= 0.0f) worst = std::max(worst, std::fabs(p - prev));
            prev = p;
            used += static_cast<size_t>(std::snprintf(row + used, sizeof row - used, " %.2f", p));
        }
        if (print) std::printf("arch cone, spread %.2f, %.0f m past: %s\n", minSpread, past, row);
    }
    t_gridMinSpread = 0.0f;
    t_mapAA = 0.0f;
    return worst;
}
void ArchConeChecks() {
    Builder b(10, 8);
    b.Room(0, 0, 4, 8, 3, true);
    b.Room(4, 0, 8, 8, 4, true);
    for (int z = 0; z < 8; z++) {
        const int32_t w = b.Wall(false, 4, z);
        if (z == 2) b.Open(w, kCutArch, 0.0f, 2.4f, 0.03f, 1.0f);
        if (z == 3) b.Open(w, kCutArch, 0.0f, 2.4f, 0.0f, 0.97f);
    }
    const float hard = ArchConeStep(b, 0.0f, true), soft = ArchConeStep(b, kInnerSoftSpread, true);
    std::printf("arch cone: largest step between floor texels %.3f (lamp radius %.2f), %.3f (soft opening edges, spread %.2f)\n", hard, Penumbra::Radius(), soft,
                kInnerSoftSpread);
    Check(hard > 0.3f, "arch cone: the edge from the jambs is a hard step at the lamp's own radius (reproduced)");
    Check(soft < 0.75f * hard, "arch cone: soft opening edges take a third of the step off (no texel stair)");
    Check(kInnerSoftSpread <= 0.3f, "arch cone: the spread stays narrow enough to keep the shape of the arch or window");
    // the middle of the cone keeps the whole light
    t_gridMinSpread = kInnerSoftSpread;
    const float mid = Pass(b.g, 1.0f, 2.18f, 2.0f, 5.0f, 0.0f, 3.0f);
    t_gridMinSpread = 0.0f;
    Check(mid >= 0.99f, "arch cone: the middle of the cone keeps the whole light");
}

// (2.15.3) Real window sizes, wall thickness, floor-level sills in the outside walls' copy and the window's glass. A wall on
// z = 4 from x = 1 to 11 with one opening in cell x = 5 (u 0.1 .. 0.9: jambs at x 5.1 and 5.9).
struct ThickWall {
    Builder b{12, 12};
    StoryWallCopy c;
    explicit ThickWall(uint8_t kind, float sill = 0.0f, float head = 2.4f) {
        for (int x = 1; x < 11; x++) {
            const int32_t s = b.Wall(true, x, 4);
            if (x == 5) b.Open(s, kind, sill, head, 0.1f, 0.9f);
        }
        b.g.openings[0].glass = kind == kCutWindow ? WallOpenings::kWindowPass : 1.0f; // (as PlaceGridOpenings sets it)
        b.g.xf = Identity();
        c.segs.push_back(WallSeg{1.0f, 4.0f, 11.0f, 4.0f, 0.0f, 3.0f});
        FillWallPatches(b.g, c);
    }
    // the light through the opening for rays at `deg` off the wall's normal, integrated over where they cross the line (m):
    // the beam's width; grid: the room solves' walk, else the render thread's copy
    float Width(float deg, bool grid) {
        const float k = std::tan(deg * 3.14159265f / 180.0f);
        float sum = 0.0f;
        for (float x = 4.6f; x < 6.4f; x += 0.002f) {
            const float A[3] = {x - 2.0f * k, 1.2f, 2.0f}, B[3] = {x + 0.5f * k, 1.2f, 4.5f};
            GridWhy why{};
            sum += 0.002f * (grid ? GridPassImpl(b.g, A, B, why) : SegShare(c, 0, A[0], A[1], A[2], B[0], B[1], B[2]));
        }
        return sum;
    }
};
void OpeningShapeChecks() {
    Penumbra::SetRadius(0.02f);
    {
        // thickness: 0.1 m (two faces 0.05 m off the line, FUN_006AB280); at 60 degrees each jamb takes 0.05 x tan 60 = 0.087 m
        ThickWall t(kCutArch);
        const float g0 = t.Width(0.0f, true), g60 = t.Width(60.0f, true), c0 = t.Width(0.0f, false), c60 = t.Width(60.0f, false);
        std::printf("wall thickness: beam through a 0.8 m arch at 0 / 60 degrees: grid walk %.3f / %.3f m, walls' copy %.3f / %.3f m (expected 0.800 / 0.627)\n", g0, g60, c0,
                    c60);
        Check(std::fabs(g0 - 0.8f) < 0.01f && std::fabs(c0 - 0.8f) < 0.01f, "wall thickness: no narrowing at normal incidence");
        Check(std::fabs(g60 - (0.8f - 2.0f * 0.05f * std::sqrt(3.0f))) < 0.02f, "wall thickness: the grid walk's beam narrows by 2 x 0.05 x tan 60 at 60 degrees");
        Check(std::fabs(c60 - g60) < 0.02f, "wall thickness: the walls' copy narrows the beam as the grid walk does");
        // a ray crossing the line 5 cm inside the jamb at 60 degrees meets the jamb at the far face; straight on it passes
        const float k = std::sqrt(3.0f);
        Check(Pass(t.b.g, 5.85f - 2.0f * k, 1.2f, 2.0f, 5.85f + 0.5f * k, 1.2f, 4.5f) < 0.05f, "wall thickness: a grazing ray near the jamb is stopped by the wall's depth");
        Check(Pass(t.b.g, 5.85f, 1.2f, 2.0f, 5.85f, 1.2f, 4.5f) >= 0.99f, "wall thickness: the same crossing straight on passes");
        // a crossing far from any opening gives what it did
        Check(Pass(t.b.g, 8.5f - 2.0f * k, 3.5f, 2.0f, 8.5f + 0.5f * k, 3.5f, 4.5f) >= 0.99f && Pass(t.b.g, 8.5f - 2.0f * k, 1.2f, 2.0f, 8.5f + 0.5f * k, 1.2f, 4.5f) == 0.0f,
              "wall thickness: walls without an opening as before (over the top passes, through the wall stops)");
    }
    {
        // glass: a window passes kWindowPass at every crossing of its hole, the beam's width x that share
        ThickWall t(kCutWindow, 0.85f, 2.25f);
        const float g0 = t.Width(0.0f, true), c0 = t.Width(0.0f, false);
        std::printf("window glass: %.3f of the light (glass %.2f x frame %.2f); beam x share %.3f grid walk, %.3f walls' copy\n", WallOpenings::kWindowPass,
                    WallOpenings::kGlassPass, WallOpenings::kFrameOpen, g0, c0);
        Check(std::fabs(g0 - 0.8f * WallOpenings::kWindowPass) < 0.01f && std::fabs(c0 - 0.8f * WallOpenings::kWindowPass) < 0.01f, "window glass: the window passes its share");
        ThickWall a(kCutArch);
        Check(a.Width(0.0f, true) > 0.79f && a.Width(0.0f, false) > 0.79f, "window glass: an arch passes all of it");
    }
    {
        // floor-level sill in the walls' copy: an outdoor lamp through an arch onto the ground just past it (render thread and
        // the ground shade), with the flag FillWallPatches sets and without it (as before)
        ThickWall t(kCutArch);
        Check(t.c.patches.size() == 1 && t.c.patches[0].floorSill == 1 && std::fabs(t.c.patches[0].glass - 1.0f) < 1e-6f, "floor sill: the arch's patch stands on the floor");
        StoryWallCopy old = t.c;
        old.patches[0].floorSill = 0;
        GroundShadow::Lamp L{5.5f, 2.2f, 2.0f, 1.0f};
        GroundShadow::Wall w{1.0f, 4.0f, 11.0f, 4.0f, 0.0f, 3.0f, 0, 1};
        float worst = 1.0f, worstOld = 1.0f, soft = 1.0f, softOld = 1.0f;
        for (float z : {4.02f, 4.06f, 4.125f, 4.25f, 4.5f}) {
            worst = std::min(worst, SegShare(t.c, 0, 5.5f, 2.2f, 2.0f, 5.5f, 0.0f, z));
            worstOld = std::min(worstOld, SegShare(old, 0, 5.5f, 2.2f, 2.0f, 5.5f, 0.0f, z));
            soft = std::min(soft, GroundShadow::Pass(L, 5.5f, 0.0f, z, w, t.c.patches.data(), true));
            softOld = std::min(softOld, GroundShadow::Pass(L, 5.5f, 0.0f, z, w, old.patches.data(), true));
        }
        std::printf("floor sill (walls' copy): the ground just past the arch keeps %.3f of the lamp (before %.3f); ground shade %.3f (before %.3f)\n", worst, worstOld, soft,
                    softOld);
        Check(worst >= 0.99f && soft >= 0.99f, "floor sill: the walls' copy and the ground shade do not shade the ground past an arch with a sill at the floor");
        ThickWall wdw(kCutWindow, 0.85f, 2.25f);
        Check(wdw.c.patches[0].floorSill == 0 && std::fabs(wdw.c.patches[0].glass - WallOpenings::kWindowPass) < 1e-6f, "floor sill: a window's raised sill keeps its rim");
    }
    Penumbra::SetRadius(Penumbra::kDefaultRadius);
    {
        // real window sizes: a window in cell x = 5 of DoorRule's wall z = 4 (a closed door beside it) with a pane in front of
        // each face (half extents 0.3 along, 0.5 up, centred 1.5 m up: u 0.2 .. 0.8, sill 1.0, head 2.0)
        const GlassLight in{5.5f, 1.5f, 3.95f, 0.3f, 0.5f, 0.0f}, out{5.5f, 1.5f, 4.05f, 0.3f, 0.5f, 0.0f};
        DoorRule plain(kCutWindow, kCutDoor, true);
        PaneShapes panes;
        WindowPanes(plain.b.g, plain.cuts, {in, out}, panes);
        Check(panes.size() == 1 && panes.count(EdgeKey(5, 4, 6, 4)), "window size: the window's cell takes its panes' shape");
        DoorRule d(kCutWindow, kCutDoor, true);
        d.b.g.openings.clear(), d.b.g.cutsOnWall = d.b.g.cutsClosed = d.b.g.glassDoors = 0;
        for (int& k : d.b.g.kinds) k = 0;
        for (GridEdge& e : d.b.g.edges) e.open = 0;
        PlaceGridOpenings(d.b.g, d.cuts, true, {}, [](const CutRec&, GridOpening&) {}, &panes);
        const GridOpening& o = d.b.g.openings[0];
        std::printf("window size from its panes: u %.2f .. %.2f, sill %.2f, head %.2f (defaults u 0.10 .. 0.90, sill 0.85, head 2.25)\n", o.u0, o.u1, o.sill, o.head[2]);
        Check(o.shaped == 2 && std::fabs(o.u0 - 0.2f) < 1e-4f && std::fabs(o.u1 - 0.8f) < 1e-4f && std::fabs(o.sill - 1.0f) < 1e-4f && std::fabs(o.head[0] - 2.0f) < 1e-4f &&
                  std::fabs(o.head[4] - 2.0f) < 1e-4f,
              "window size: jambs, sill and head from the panes' rectangle");
        Check(d.b.g.paneSized == 1 && d.b.g.windowCuts.size() == 1 && d.b.g.paneSig == PaneSig(panes) && d.b.g.paneSig != PaneSig({}), "window size: counted and stamped");
        // a ray 0.9 m up passes the default sill (0.85) but not the panes' (1.0); 2.1 m up the default head (2.25) but not the panes'
        Check(Glass(Pass(d.b.g, 5.5f, 1.5f, 1.0f, 5.5f, 1.5f, 6.5f)) && Pass(d.b.g, 5.5f, 0.9f, 1.0f, 5.5f, 0.9f, 6.5f) < 0.05f &&
                  Pass(d.b.g, 5.5f, 2.1f, 1.0f, 5.5f, 2.1f, 6.5f) < 0.05f && Pass(d.b.g, 5.15f, 1.5f, 1.0f, 5.15f, 1.5f, 6.5f) < 0.05f,
              "window size: light through the glass only, not the defaults' larger hole");
        Check(Pass(plain.b.g, 5.5f, 0.9f, 1.0f, 5.5f, 0.9f, 6.5f) > 0.5f, "window size: with no pane the defaults stay (0.9 m up passes)");
        // panes that do not belong to the window: on a perpendicular wall (extent across the line), in the next cell, a size
        // out of the limits, no size read; a pane moved changes the stamp (EnsureStoryGrid builds the grid again)
        PaneShapes none;
        WindowPanes(plain.b.g, plain.cuts, {GlassLight{5.5f, 1.5f, 3.95f, 0.0f, 0.5f, 0.3f}}, none);
        Check(none.empty(), "window size: a pane across the wall's line is not this window's");
        WindowPanes(plain.b.g, plain.cuts, {GlassLight{6.5f, 1.5f, 4.05f, 0.3f, 0.5f, 0.0f}}, none);
        Check(none.empty(), "window size: a pane in the next cell is not this window's");
        WindowPanes(plain.b.g, plain.cuts, {GlassLight{5.5f, 1.5f, 4.05f, 0.3f, 0.05f, 0.0f}}, none);
        Check(none.empty(), "window size: a pane under 0.15 m high leaves the defaults");
        WindowPanes(plain.b.g, plain.cuts, {GlassLight{5.5f, 1.5f, 4.05f}}, none);
        Check(none.empty(), "window size: a window light with no size read leaves the defaults");
        PaneShapes moved;
        WindowPanes(plain.b.g, plain.cuts, {GlassLight{5.5f, 1.6f, 4.05f, 0.3f, 0.5f, 0.0f}}, moved);
        Check(moved.size() == 1 && PaneSig(moved) != PaneSig(panes), "window size: a pane moved changes the stamp");
    }
}

void RaisedWallSpanChecks() {
    using namespace WallSampleSpan;
    const float base = 20.708f, foot = 22.947f, top = 23.923f;
    const float height = top - foot;
    Check(RaisedCell(foot, base, height, height, height), "raised gable exceeds the native light span");
    Check(!RaisedCell(19.951f, 19.958f, 2.996f, 2.996f, 2.996f), "wall below the gable keeps its native span");
    Check(RaisedCell(1.0f, 0.0f, 1.0f, 1.0f, 1.0f), "short raised cells use their foot even below the native top");
    Check(!RaisedCell(1.0f, 0.0f, 3.1f, 3.1f, 3.1f), "tall wall retains the existing stretch path");
    Check(!RaisedCell(2.3f, 0.0f, 0.1f, 1.0f, 1.0f), "unsupported thin edge retains the native mapping");
    Check(!RaisedCell(4.0f, 0.0f, 1.0f, 1.0f, 1.0f), "distant span is not reinterpreted");
    Check(ShiftFoot(-1.9f, 0.0f, 1.0f, 1.0f, 1.0f), "existing lower-foot correction remains active");
    Check(!ShiftFoot(0.0f, 0.0f, 3.0f, 3.0f, 3.0f), "ordinary wall keeps its span");
    Check(RaisedCell(2.3f, 0.0f, 0.5f, 0.5f, 0.5f) && RaisedCell(2.3f, 0.0f, 1.0f, 1.0f, 1.0f),
          "a gable height edit retains the same reference at its neighbours");
    // The native clamp cannot represent the captured top. Moving the sample base
    // and UV base together preserves world height through the whole drawn face.
    const float oldTop = base + 3.0f * std::clamp((top - base) / 3.0f, 0.0f, 1.0f);
    Check(top - oldTop > 0.2f, "native top clamps more than twenty centimetres below the face");
    for (int i = 0; i <= 1000; ++i) {
        const float y = foot + height * static_cast<float>(i) / 1000.0f;
        const float uv = std::clamp((y - foot) / 3.0f, 0.0f, 1.0f);
        const float sampledY = foot + 3.0f * uv;
        Check(std::fabs(sampledY - y) < 1e-5f, "raised wall reads light at its drawn world height");
    }
    for (int i = -400; i <= 400; ++i) {
        const float f = static_cast<float>(i) / 100.0f;
        const bool old = f < -0.05f && f > -3.2f;
        if (f <= 0.0f) Check(ShiftFoot(f, 0.0f, 1.0f, 1.0f, 1.0f) == old, "lower-foot policy remains equivalent");
    }
}

void PillarLightChecks() {
    const float cap[2][4] = {{1, 0, 0, 0.497f}, {0, 1, 0, 0}};
    const float head[3] = {0, 2.372f, 0};
    const float behind[3] = {0.6946f, 0.75f, 0.7919f}, clear[3] = {3.0f, 0.75f, 3.0f}, above[3] = {0, 2.0f, 0};
    Check(LampCapShadow::Pass(cap, head, behind, 0.15f) < 0.01f, "captured deck ray crosses the pillar's opaque cap");
    Check(LampCapShadow::Pass(cap, head, clear, 0.15f) > 0.99f, "a stair pixel past the cap's shadow keeps its lamp");
    Check(LampCapShadow::Pass(cap, head, above, 0.15f) == 1.0f, "the cap never blocks a receiver above it");
    const float disabled[2][4]{};
    Check(LampCapShadow::Pass(disabled, head, behind, 0.15f) == 1.0f, "an unknown or incomplete cap leaves lighting unchanged");
    WallTopCell top;
    Check(!MeasuredShortTop(top), "unmeasured wall retains its native blocker");
    top.set = true;
    top.foot = 0.739f;
    Check(KeepWallTop(top, 1.125f, 1.125f, 1.125f) && MeasuredShortTop(top), "captured pillar keeps its real short top");
    Check(!KeepWallTop(top, 0.5f, 0.5f, 0.5f) && top.hl == 1.125f, "lower geometry cannot shrink a known blocker");
    Builder b(8, 8);
    const auto idx = b.Wall(true, 3, 4);
    auto& e = b.g.edges[idx];
    e.foot = e.base = top.foot;
    e.topL = top.foot + top.hl, e.topM = top.foot + top.hm, e.topR = top.foot + top.hr;
    e.shortTop = MeasuredShortTop(top);
    GridWhy why;
    Check(Pass(b.g, 3.5f, 2.372f, 3.0f, 3.5f, 1.5f, 5.0f, &why) > 0.5f && why.shortTop,
          "lamp above captured pillar reaches deck past its physical top");
    why = {};
    Check(Pass(b.g, 3.5f, 1.5f, 3.0f, 3.5f, 1.0f, 5.0f, &why) < 0.01f && !why.shortTop,
          "the same pillar still blocks light through its solid side");
    StoryWallCopy copy;
    copy.segs.push_back(WallSeg{});
    copy.segs[0].x0 = 3.0f, copy.segs[0].x1 = 4.0f;
    copy.segs[0].z0 = copy.segs[0].z1 = 4.0f;
    copy.segs[0].y0 = 0.0f, copy.segs[0].y1 = 3.0f;
    b.g.xf = Identity();
    FillWallPatches(b.g, copy);
    Check(copy.lowered == 1 && copy.patches.size() == 1 && std::fabs(copy.patches[0].top0 - 1.864f) < 0.001f,
          "ground and object shadow copy uses the captured pillar top");
    Check(KeepWallTop(top, 3.0f, 3.0f, 3.0f) && !MeasuredShortTop(top), "full wall replaces a previously short measure");
    e.topL = e.topM = e.topR = 3.0f, e.shortTop = false;
    why = {};
    Check(Pass(b.g, 3.5f, 2.372f, 3.0f, 3.5f, 1.5f, 5.0f, &why) < 0.01f && !why.shortTop,
          "ordinary full wall still blocks the porch ray");
    Check(KeepWallTop(top, 4.0f, 3.5f, 3.2f) && top.tall && !MeasuredShortTop(top), "tall gable protection remains active");
    top = {};
    KeepWallTop(top, 3.01f, 3.01f, 3.01f);
    Check(KeepWallTop(top, 3.025f, 3.025f, 3.025f) && top.tall, "crossing the tall threshold always invalidates the grid");
}

// Outdoor light through openings at the outdoor scale (opening_lamp_balance.h), replayed on the light capture of a green sconce
// (intensity 1.7, colour (0, 1, 0), a story-0 room-0 lamp listed twice) beside a kitchen behind a glass door: the courtyard
// draws the lot map x Ground brightness 0.75 x Lot lamp brightness 0.756 (the player's) and the kitchen floor showed 0.808.
// The indoor chain: the solve's sum x the room's normalisation, its curve (GpuLampLaw::Tone), the pack's cut at 1, the
// room-lit floor shader's curve on map x albedo (PS 44ECECA0 / 981C53E8: y (2 / (1 + 2^(-4.2 m)) - 1) / m, m = 0.333 (r + g +
// b), a D3D `exp` being 2^x; c2.z = 4.2). The ground: albedo x scale x the outdoor texel (its sum's hue kept past 1).
void FloorDrawRgb(const float map[3], float albedo, float out[3]) {
    const float y[3] = {map[0] * albedo, map[1] * albedo, map[2] * albedo};
    const float m = (y[0] + y[1] + y[2]) * 0.333f;
    const float w = m > 1e-6f ? (2.0f / (1.0f + std::exp2(-4.2f * m)) - 1.0f) / m : 4.2f * 0.6931472f * 0.5f;
    for (int i = 0; i < 3; i++) out[i] = std::min(1.0f, y[i] * w);
}
float FloorDraw(float map, float albedo) { // one channel of a saturated green texel: mean = a third of it
    const float c[3] = {0.0f, map, 0.0f};
    float o[3];
    FloorDrawRgb(c, albedo, o);
    return o[1];
}
// One entry of a lamp of colour `lamp` (largest channel 1) at a texel, e its law there; `times` entries; `pass` the opening's
// share (glass). stage 0: the chain before the balance (no cut, the room's normalisation); 1: the balance as it was first (a
// cut per channel, no response); 2: production (CapEntry, the outdoor scale, MaxResponse)
void IndoorDraw(const float lamp[3], float e, int times, float pass, float norm, int stage, const OpeningLampBalance::Scales& s, float albedo, float out[3]) {
    const float up[3] = {0.0f, 1.0f, 0.0f};
    float c[3] = {lamp[0] * e, lamp[1] * e, lamp[2] * e};
    if (stage == 1)
        for (float& v : c) v = std::min(v, 1.0f / static_cast<float>(times));
    if (stage == 2) OpeningLampBalance::CapEntry(c, times);
    const float k = stage ? OpeningLampBalance::Factor(s, up, norm, false) : 1.0f;
    for (float& v : c) v *= pass * k;
    if (stage == 2) {
        const float q = OpeningLampBalance::MaxResponse(c, static_cast<float>(times) * norm);
        for (float& v : c) v *= q;
    }
    float x[3] = {c[0] * times * norm, c[1] * times * norm, c[2] * times * norm}, t[3];
    GpuLampLaw::Tone(x, t);
    for (float& v : t) v = std::min(v, 1.0f);
    FloorDrawRgb(t, albedo, out);
}
float IndoorGreen(float entry, int times, float pass, float norm, bool fixed, const OpeningLampBalance::Scales& s, float albedo) {
    const float green[3] = {0.0f, 1.0f, 0.0f};
    float o[3];
    IndoorDraw(green, entry, times, pass, norm, fixed ? 2 : 0, s, albedo, o);
    return o[1];
}
// The same lamp outdoors: albedo x scale x its two entries' sum, hue kept past 1 (OutdoorDeltaModel::KeepHue)
void OutdoorDraw(const float lamp[3], float e, float scale, float albedo, float out[3]) {
    float S[3] = {2.0f * e * lamp[0], 2.0f * e * lamp[1], 2.0f * e * lamp[2]};
    const float m = std::max({S[0], S[1], S[2]});
    for (int i = 0; i < 3; i++) out[i] = albedo * scale * (m > 1.0f ? S[i] / m : S[i]);
}
void BalanceChecks() {
    const OpeningLampBalance::Scales s = OpeningLampBalance::From(0.75f, 0.756f, true, 0.30f, true);
    Check(std::fabs(s.ground - 0.567f) < 1e-4f && std::fabs(s.wall - 0.30f) < 1e-6f, "the player's scales: floors 0.75 x 0.756, walls 0.30");
    const float up[3] = {0, 1, 0}, side[3] = {1, 0, 0};
    Check(std::fabs(OpeningLampBalance::Factor(s, up, 1.0f, false) - 0.567f) < 1e-4f, "a floor texel takes the ground's scale");
    Check(std::fabs(OpeningLampBalance::Factor(s, side, 1.0f, false) - 0.30f) < 1e-6f, "a wall texel takes the walls' scale");
    Check(std::fabs(OpeningLampBalance::Factor(s, nullptr, 1.0f, false) - 0.567f) < 1e-4f, "a directional sample (no normal) takes the ground's");
    Check(std::fabs(OpeningLampBalance::Factor(s, up, 1.5f, false) - 0.567f / 1.5f) < 1e-4f, "a boosted room does not boost the outdoor lamp");
    Check(std::fabs(OpeningLampBalance::Factor(s, up, 1.5f, true) - 0.567f) < 1e-4f, "a room solved as outdoor has no normalisation");
    Check(std::fabs(OpeningLampBalance::Factor(s, up, 1e9f, false) - 0.567f) < 1e-4f, "an unreadable normalisation counts as 1");
    const OpeningLampBalance::Scales off = OpeningLampBalance::From(0.75f, 0.756f, false, 0.30f, false);
    Check(off.ground == 1.0f && off.wall == 1.0f, "lot pass and walls off: the game's scale");
    Check(!OpeningLampBalance::Moved(s, OpeningLampBalance::From(0.751f, 0.756f, true, 0.30f, true)) &&
              OpeningLampBalance::Moved(s, OpeningLampBalance::From(0.80f, 0.756f, true, 0.30f, true)), "a slider moved by 0.1% relights nothing, by 5% every room");
    float capped[3] = {0.2f, 1.7f, 0.0f};
    OpeningLampBalance::CapEntry(capped, 2);
    Check(std::fabs(capped[0] - 0.2f * 0.5f / 1.7f) < 1e-6f && std::fabs(capped[1] - 0.5f) < 1e-6f, "an entry of a lamp listed twice holds at most half the outdoor cut, its hue kept");
    // the capture: the kitchen pixel (stone albedo 0.8, glass 0.765, norm 1) showed 0.808, a map of 0.71 per the floor curve (the
    // capture's map ran 0.62 to 0.97 green over the kitchen texels by the door)
    const float albedo = 0.8f, glass = 0.765f;
    Check(std::fabs(FloorDraw(0.71f, albedo) - 0.808f) < 0.01f, "the floor curve gives the captured 0.808 from a map of 0.71");
    int worse = 0, fixedWorse = 0;
    float before = 0, after = 0, ground = 0;
    for (int i = 1; i <= 200; i++) { // one entry's colour from 0.025 to 5 (both entries: up to 10, the cut 2 x Cmax)
        const float e = 0.025f * static_cast<float>(i);
        const float out = albedo * s.ground * std::min(2.0f * e, 1.0f); // the courtyard at the same distance, no wall between
        const float was = IndoorGreen(e, 2, glass, 1.0f, false, s, albedo), now = IndoorGreen(e, 2, glass, 1.0f, true, s, albedo);
        if (was > out + 1e-4f) ++worse;
        // (under a mean of 0.01 the room solve's curve leaves the sum whole, GpuLampLaw::Tone: the game's own step, a screen
        // value under 0.04; the entries from 0.05 up are compared)
        if (e >= 0.05f && now > out + 1e-4f) ++fixedWorse;
        if (i == 40) before = was, after = now, ground = out; // e = 1 (the kitchen floor near the door)
    }
    std::printf("Green sconce, entry 1.0: ground %.3f, kitchen before %.3f, after %.3f; samples brighter indoors than the ground: before %d of 200, after %d\n", ground, before, after,
                worse, fixedWorse);
    Check(worse > 150, "before: the kitchen brighter than the courtyard at almost every distance");
    Check(fixedWorse == 0, "after: never brighter than the ground at the same distance");
    Check(after > 0.5f * ground, "after: still lit through the glass (no black room)");
}

// The same lamp outdoors and through an opening at the same distance (opening_lamp_balance.h CapEntry, MaxResponse): a red
// sconce lit a kitchen behind its glass door redder and brighter than its own courtyard (a lighting snapshot: the kitchen
// floor (0.53, 0.05, 0.04) on screen, the courtyard by the lamp (0.44, 0.18, 0.15) with a white lamp and the sky in it). Indoors
// the same lamp must be no brighter than outdoors on the same floor, of the lamp's own hue, and lit alike whatever its colour.
void OpeningColourChecks() {
    const float albedo = 0.8f, glass = 0.765f;
    const float lamps[][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 0.5f, 0.15f}, {1, 0.98f, 0.85f}, {1, 1, 1}};
    const float white[3] = {1, 1, 1};
    const float grounds[] = {0.567f, 1.0f, 2.25f}; // the player's (0.75 x 0.756), the game's, Ground 150% x Lot lamps 150%
    int brighter[3] = {}, hue[3] = {}, uneven[3] = {}, n = 0;
    float worstUneven[3] = {};
    for (float g : grounds) {
        OpeningLampBalance::Scales s;
        s.ground = g;
        for (const auto& lamp : lamps)
            for (int i = 2; i <= 120; i++) { // one entry's law from 0.05 to 3 (both entries up to 6; the cut is 2 x Cmax)
                const float e = 0.025f * static_cast<float>(i);
                float out[3], S[3];
                OutdoorDraw(lamp, e, g, albedo, out);
                OutdoorDraw(lamp, e, 1.0f, 1.0f, S);
                const float outMax = std::min(std::max({out[0], out[1], out[2]}), 1.0f), sMax = std::max({S[0], S[1], S[2]});
                ++n;
                for (int stage = 0; stage < 3; stage++) {
                    float in[3], ref[3];
                    IndoorDraw(lamp, e, 2, glass, 1.0f, stage, s, albedo, in);
                    IndoorDraw(white, e, 2, glass, 1.0f, stage, s, albedo, ref);
                    const float inMax = std::max({in[0], in[1], in[2]}), refMax = std::max({ref[0], ref[1], ref[2]});
                    if (inMax > outMax + 1e-4f) ++brighter[stage];
                    // the hue: each channel over the largest, indoors and outdoors (the screen's cut at 1 left out)
                    bool off = false;
                    for (int c = 0; c < 3; c++) off = off || (inMax > 0.02f && std::fabs(in[c] / inMax - S[c] / sMax) > 0.03f);
                    if (off) ++hue[stage];
                    // lit alike whatever its colour: its largest channel as a white lamp's of the same strength, never more (the
                    // response takes a floor of albedo 1: on a darker floor a colour ends a little under the white, at the
                    // player's scale under 3%)
                    const float d = refMax > 1e-4f ? inMax / refMax - 1.0f : 0.0f;
                    if (d > (stage == 2 ? 0.005f : 0.03f) || d < (g < 0.6f ? -0.03f : -0.10f)) ++uneven[stage];
                    if (std::fabs(d) > std::fabs(worstUneven[stage])) worstUneven[stage] = d;
                }
            }
    }
    std::printf("Same lamp outdoors and through an opening, %d cases: brighter indoors before the balance %d, with the first balance %d, now %d; "
                "hue off %d, %d, now %d; a colour lit unlike white %d (worst %+.0f%%), %d (worst %+.0f%%), now %d (worst %+.1f%%)\n",
                n, brighter[0], brighter[1], brighter[2], hue[0], hue[1], hue[2], uneven[0], 100.0f * worstUneven[0], uneven[1], 100.0f * worstUneven[1], uneven[2],
                100.0f * worstUneven[2]);
    Check(brighter[1] == 0 && brighter[2] == 0, "a lamp through an opening is never brighter than outdoors on the same floor");
    Check(hue[1] > 0 && hue[2] == 0, "before: a strong orange cut channel by channel came in paler; now every lamp keeps its hue indoors");
    Check(uneven[1] > 0 && uneven[2] == 0, "before: a saturated lamp lit the room more than a white one (the curves' mean); now never more, and alike within 3% at the player's scale");
    // the red sconce by the kitchen door (law 1 per entry: both entries past the outdoor cut)
    const float red[3] = {1, 0, 0};
    for (float g : {0.567f, 2.25f}) {
        OpeningLampBalance::Scales s;
        s.ground = g;
        float out[3], was[3], now[3], wh[3];
        OutdoorDraw(red, 1.0f, g, albedo, out);
        IndoorDraw(red, 1.0f, 2, glass, 1.0f, 1, s, albedo, was);
        IndoorDraw(red, 1.0f, 2, glass, 1.0f, 2, s, albedo, now);
        IndoorDraw(white, 1.0f, 2, glass, 1.0f, 2, s, albedo, wh);
        std::printf("  red sconce, law 1, floor scale %.3f: courtyard floor %.3f (screen %.3f), kitchen floor %.3f with the first balance, %.3f now (a white lamp %.3f)\n", g,
                    out[0], std::min(out[0], 1.0f), was[0], now[0], wh[0]);
    }
    // the response: a white share unchanged, a saturated one never raised
    const float grey[3] = {0.3f, 0.3f, 0.3f}, dim[3] = {0.004f, 0.0f, 0.0f}, pure[3] = {0.4f, 0.0f, 0.0f};
    Check(OpeningLampBalance::MaxResponse(grey, 2.0f) == 1.0f && OpeningLampBalance::MaxResponse(dim, 2.0f) == 1.0f, "a white share and one both curves leave alone keep 1");
    const float q = OpeningLampBalance::MaxResponse(pure, 2.0f);
    Check(q > 0.0f && q < 1.0f, "a saturated share is scaled down, never up");
    float orange[3] = {1.7f, 0.85f, 0.26f};
    OpeningLampBalance::CapEntry(orange, 2);
    Check(std::fabs(orange[0] - 0.5f) < 1e-6f && std::fabs(orange[1] - 0.25f) < 1e-6f && std::fabs(orange[2] - 0.26f * 0.5f / 1.7f) < 1e-6f, "an orange entry keeps its hue under the cut");
}
// The cut at the opening (OpeningLampBalance::OpeningGain, EntryScale), replayed on three light captures of the red sconce
// by the kitchen (the lot's floor map, lot space): the lamp 2.2 m over the floor at (25.0, 22.8), 1 m outside the kitchen's
// glass doors (the wall x = 26, z 20 to 23), the kitchen beyond. The law of each of its two entries is half of
// 1.7 x min(2, 12.75 n.l / d^2), the capture's courtyard map (1 up to 4.6 m from the lamp, then the law: 0.060 at 9.3 m for
// 0.060) and its kitchen map (0.21 flat to 3.4 m, then falling with it) read so. A line from the lamp through the door: the
// kitchen floor must fall off from the door with the law and stay under the courtyard floor at the door x the glass.
float SconceEntry(float x, float y, float z, const float L[3]) {
    const float dx = x - L[0], dy = y - L[1], dz = z - L[2], d2 = dx * dx + dy * dy + dz * dz;
    const float ndl = std::max(0.0f, -dy) / std::sqrt(d2);
    return 0.5f * 1.7f * std::min(2.0f, 12.75f * ndl / d2);
}
// One kitchen floor point through the walls of b, red; gainOn false: the cut held at 1 / entries wherever it reached (CapEntry)
float KitchenFloor(const StoryGrid& g, const float L[3], float x, float z, bool gainOn, const OpeningLampBalance::Scales& s, float albedo, float* tOpen = nullptr) {
    const float P[3] = {x, 0.0f, z}, up[3] = {0.0f, 1.0f, 0.0f};
    GridWhy why{};
    const float pass = GridPassImpl(g, L, P, why);
    if (tOpen) *tOpen = why.tOpen;
    const float e = SconceEntry(x, 0.0f, z, L);
    const float gain = gainOn ? OpeningLampBalance::OpeningGain(L, P, up, why.tOpen) : 1.0f;
    float c[3] = {e * OpeningLampBalance::EntryScale(e, 2, gain) * pass, 0.0f, 0.0f};
    const float k = OpeningLampBalance::Factor(s, up, 1.0f, false);
    for (float& v : c) v *= k;
    const float q = OpeningLampBalance::MaxResponse(c, 2.0f);
    float X[3] = {2.0f * c[0] * q, 0.0f, 0.0f}, t[3], out[3];
    GpuLampLaw::Tone(X, t);
    for (float& v : t) v = std::min(v, 1.0f);
    FloorDrawRgb(t, albedo, out);
    return out[0];
}
void OpeningFalloffChecks() {
    for (int i = 0; i <= 400; i++) { // the cut at gain 1 is the old one
        const float m = 0.01f * static_cast<float>(i);
        float c[3] = {m, 0.3f * m, 0.0f};
        OpeningLampBalance::CapEntry(c, 2);
        if (std::fabs(m * OpeningLampBalance::EntryScale(m, 2, 1.0f) - c[0]) > 1e-5f) {
            Check(false, "EntryScale at gain 1 is CapEntry");
            break;
        }
    }
    Check(OpeningLampBalance::EntryScale(0.3f, 2, 1.5f) == 1.0f, "an opening under the outdoor cut keeps the entry whole");
    Check(OpeningLampBalance::OpeningGain(std::array<float, 3>{0, 2, 0}.data(), std::array<float, 3>{3, 0, 0}.data(), nullptr, -1.0f) == 1.0f,
          "no opening known: gain 1");
    Builder b(40, 40);
    b.Room(26, 16, 34, 28, 48, true);
    for (int z = 16; z < 28; z++) {
        const int32_t e = b.Wall(false, 26, z);
        b.Wall(false, 34, z);
        if (z >= 20 && z < 23) {
            b.Open(e, kCutDoor, 0.0f, 2.1f, 0.0f, 1.0f);
            b.g.openings.back().glass = WallOpenings::kWindowPass; // (a door open only for its glass)
        }
    }
    for (int x = 26; x < 34; x++) b.Wall(true, x, 16), b.Wall(true, x, 28);
    const float L[3] = {25.0f, 2.2f, 22.8f};
    float t = 0.0f;
    KitchenFloor(b.g, L, 28.0f, 21.98f, true, {}, 0.8f, &t);
    Check(std::fabs(t - 1.0f / 3.0f) < 0.01f, "the walls' walk places the glass door a third of the way to a point 2 m in");
    OpeningLampBalance::Scales s;
    s.ground = 0.567f; // the player's Ground 75% x Lot lamps 75.6%
    const float albedo = 0.8f, z = 21.98f;
    // the courtyard floor at the door's outer side, both entries cut at 1 (the outdoor map)
    const float door = albedo * s.ground * std::min(1.0f, 2.0f * SconceEntry(25.9f, 0.0f, z, L));
    float prevOld = 1e9f, prevNew = 1e9f;
    int flatOld = 0, notFalling = 0, overDoor = 0, overOld = 0;
    std::string profile;
    for (int i = 0; i <= 20; i++) {
        const float x = 26.25f + 0.25f * static_cast<float>(i);
        const float was = KitchenFloor(b.g, L, x, z, false, s, albedo), now = KitchenFloor(b.g, L, x, z, true, s, albedo);
        if (i > 0 && was > prevOld - 0.002f) ++flatOld;
        if (i > 0 && now > 0.005f && now > prevNew - 1e-4f) ++notFalling;
        if (now > door * WallOpenings::kWindowPass + 1e-4f) ++overDoor;
        if (now > was + 1e-4f) ++overOld;
        prevOld = was, prevNew = now;
        if (i % 4 == 0) profile += std::format(" {:.2f} m: {:.3f} -> {:.3f} (law {:.2f});", x - 26.0f, was, now, 2.0f * SconceEntry(x, 0.0f, z, L));
    }
    std::printf("Red sconce through the kitchen's glass door: courtyard floor at the door %.3f (x glass %.3f); kitchen floor before -> now, metres in:%s steps flat before %d, "
                "not falling now %d\n",
                door, door * WallOpenings::kWindowPass, profile.c_str(), flatOld, notFalling);
    Check(flatOld >= 3, "before: the kitchen floor flat from the door (the cut held wherever it reached)");
    Check(notFalling == 0, "now: the kitchen floor falls off at every step from the door in");
    Check(overDoor == 0, "now: never over the courtyard floor at the door x the glass");
    Check(overOld == 0, "now: never brighter than before");
    // a lamp far enough that the door's outer side is under the outdoor cut: nothing changes
    const float far[3] = {19.0f, 2.2f, 22.8f};
    int moved = 0;
    for (int i = 0; i <= 20; i++) {
        const float x = 26.25f + 0.25f * static_cast<float>(i);
        if (2.0f * SconceEntry(25.9f, 0.0f, z, far) < 1.0f &&
            std::fabs(KitchenFloor(b.g, far, x, z, false, s, albedo) - KitchenFloor(b.g, far, x, z, true, s, albedo)) > 1e-6f)
            ++moved;
    }
    Check(2.0f * SconceEntry(25.9f, 0.0f, z, far) < 1.0f && moved == 0, "a lamp under the outdoor cut at the door: the room unchanged");
}

// The cut of the outdoor texel, which every light reaching it shares (EntryScale's total). The light capture of a green
// sconce (1.7, (0, 1, 0), its two entries 0.64 together at the hall's glass door, under the cut alone) beside a white sconce
// on the door's wall (1, (1, 0.98, 0.85), 2.5 at the door's outer side, both entries): the courtyard's texel there is the
// sum over its largest channel, the green 0.21 of it; the hall's floor at the door took the green whole, 3.1 times that.
// Along the wall's foot beside a glass door (the light capture of a green sconce 2.9 m out from a hall's glass door, a white
// sconce flat on the door's wall 0.5 m from its jamb): the hall's floor map texel by texel (4 a metre, class 2), each lamp's
// entry through the walls and the cut at the opening. Beyond each jamb along the wall the light falls off at every texel,
// with no stretch held level before a cut: the green is gone within 2 texels of the jamb's line (the wall shades it), the
// white's grazing light (rays almost along the wall through the door) falls off with the distance.
float HallTexel(const StoryGrid& g, const float L[3], float x, float z) {
    const float P[3] = {x, 0.0f, z}, up[3] = {0.0f, 1.0f, 0.0f};
    GridWhy why{};
    t_mapAA = 0.75f * 0.25f;
    const float pass = GridPassImpl(g, L, P, why);
    t_mapAA = 0.0f;
    const float e = SconceEntry(x, 0.0f, z, L);
    return 2.0f * e * OpeningLampBalance::EntryScale(e, 2, OpeningLampBalance::OpeningGain(L, P, up, why.tOpen)) * pass;
}
void WallFootChecks() {
    Builder b(40, 40);
    b.Room(17, 18, 30, 20, 3, true);
    for (int x = 17; x < 30; x++) {
        const int32_t e = b.Wall(true, x, 20);
        b.Wall(true, x, 18);
        if (x >= 22 && x < 24) {
            b.Open(e, kCutDoor, 0.0f, 2.1f, 0.0f, 1.0f);
            b.g.openings.back().glass = WallOpenings::kWindowPass;
        }
    }
    const float green[3] = {25.0f, 2.24f, 22.86f}, white[3] = {21.5f, 2.24f, 20.17f};
    int rising = 0, lingering = 0;
    std::string foot;
    for (int r = 0; r < 3; r++) { // the three rows nearest the wall (0.125 to 0.625 m)
        const float z = 19.875f - 0.25f * static_cast<float>(r);
        float prev = 1e9f, atJamb = 0.0f;
        for (int c = 0; c < 16; c++) { // from the far jamb (x = 24) along the wall
            const float x = 23.875f + 0.25f * static_cast<float>(c), v = HallTexel(b.g, green, x, z);
            if (c == 0) atJamb = v;
            if (v > prev + 1e-6f) ++rising;
            if (c >= 3 && v > 0.05f * atJamb + 1e-4f) ++lingering;
            prev = v;
            if (r == 0 && c < 6) foot += std::format(" {:.3f}", v);
        }
    }
    float wPrev = 1e9f;
    int wRising = 0;
    for (int c = 0; c < 14; c++) { // the white's grazing light along the wall's foot, past the jamb's line
        const float v = HallTexel(b.g, white, 24.625f + 0.25f * static_cast<float>(c), 19.875f);
        if (v > wPrev + 1e-6f) ++wRising;
        wPrev = v;
    }
    std::printf("Along the wall's foot beside the glass door, the green from the jamb (x 23.875 on):%s\n", foot.c_str());
    Check(rising == 0 && lingering == 0, "beside the jamb the green falls off at every texel along the wall and is gone within 3 texels (no strip)");
    Check(wRising == 0, "the white's grazing light along the wall's foot falls off at every texel past the jamb");
}
void OpeningShareChecks() {
    int moved = 0;
    for (int i = 1; i <= 300; i++) // total = R (no other light): the lamp's own cut, bit for bit
        for (float g : {1.0f, 1.3f, 2.0f, 7.0f}) {
            const float m = 0.01f * static_cast<float>(i), R = 2.0f * m * g;
            if (OpeningLampBalance::EntryScale(m, 2, g, R) != OpeningLampBalance::EntryScale(m, 2, g) ||
                OpeningLampBalance::EntryScale(m, 2, g, -1.0f) != OpeningLampBalance::EntryScale(m, 2, g))
                ++moved;
        }
    Check(moved == 0, "no other light at the opening (or none known): the lamp's own cut, unchanged");
    const float green = 0.64f, white[3] = {2.5f, 2.45f, 2.125f};
    const float T = std::max({white[0], green + white[1], white[2]});
    const float outdoorPart = green / T; // the green's part of the courtyard's texel at the door
    const float before = green * OpeningLampBalance::EntryScale(green / 2.0f, 2, 1.0f), now = green * OpeningLampBalance::EntryScale(green / 2.0f, 2, 1.0f, T);
    std::printf("Green sconce beside a white one at a glass door: the courtyard's texel there %.2f over its largest channel, the green's part %.3f; the hall's floor "
                "at the door before %.3f (x%.2f), now %.3f\n",
                T, outdoorPart, before, before / outdoorPart, now);
    Check(before > 3.0f * outdoorPart, "before: the green entered whole, 3 times its part of the courtyard's texel beside it");
    Check(std::fabs(now - outdoorPart) < 1e-4f, "now: at the door the green is its part of the courtyard's texel there");
    // from the door in: the law at X over the texel's (gain), the same X; falls at every step, never over before, the law far in
    float prev = 1e9f;
    int notFalling = 0, overBefore = 0;
    for (int i = 0; i <= 200; i++) {
        const float g = 1.0f + 0.1f * static_cast<float>(i), m = green / 2.0f / g;
        const float v = 2.0f * m * OpeningLampBalance::EntryScale(m, 2, g, T), was = 2.0f * m * OpeningLampBalance::EntryScale(m, 2, g);
        if (v >= prev) ++notFalling;
        if (v > was + 1e-6f) ++overBefore;
        prev = v;
    }
    const float farIn = OpeningLampBalance::EntryScale(0.001f, 2, 1000.0f, T);
    Check(notFalling == 0 && overBefore == 0, "from the door in: falling at every step, never brighter than before");
    Check(farIn > 0.99f, "a faint texel far in keeps the law");
    // two white lamps, each 1.2 at the door alone: the courtyard shows their sum at the cut, the room took each at its cut
    const float each = 1.2f, beforeTwo = 2.0f * each * OpeningLampBalance::EntryScale(each / 2.0f, 2, 1.0f),
                nowTwo = 2.0f * each * OpeningLampBalance::EntryScale(each / 2.0f, 2, 1.0f, 2.0f * each);
    std::printf("Two white lamps at 1.2 each at a door: the room's sum at the door before %.2f, now %.2f (the courtyard's texel: 1)\n", beforeTwo, nowTwo);
    Check(beforeTwo > 1.9f && std::fabs(nowTwo - 1.0f) < 1e-4f, "two lamps past the cut together: the room at the door is the courtyard's texel, not twice it");
    // a total under the cut at the opening: nothing changes
    Check(OpeningLampBalance::EntryScale(0.2f, 2, 1.0f, 0.9f) == 1.0f, "an outdoor texel under the cut at the opening: the entry whole");
}

// Cut closes held (cut_close_hold.h), replayed on the log of three camera turns: windows closed at 39.083 and reopened at
// 39.751, closed at 46.352 and reopened at 46.529; a window really removed closes once.
void CutHoldChecks() {
    std::vector<CutCloseHold::Pending> p;
    int applied = 0;
    const auto apply = [&](uint64_t, int, uint32_t) { ++applied; };
    Check(CutCloseHold::NoteClose(p, 0xE8980049DC0B34C0ull, 0, 7, 39083) && p.size() == 1, "a close is held");
    Check(CutCloseHold::NoteClose(p, 0xE8980049DC0B34C0ull, 0, 7, 39200) && p.size() == 1 && p[0].at == 39083, "a repeated close keeps its first time");
    CutCloseHold::Due(p, 39750, apply);
    Check(applied == 0 && CutCloseHold::Cancel(p, 0xE8980049DC0B34C0ull, 0, 7) && p.empty(), "reopened 0.67 s later: the cut never left");
    CutCloseHold::NoteClose(p, 1, 0, 7, 46352);
    Check(!CutCloseHold::Cancel(p, 1, 1, 7) && !CutCloseHold::Cancel(p, 2, 0, 7) && p.size() == 1, "an add of another story or lot cancels nothing");
    Check(CutCloseHold::Cancel(p, 1, 0, 7), "reopened 0.18 s later");
    CutCloseHold::NoteClose(p, 1, 0, 9, 50000);
    CutCloseHold::Due(p, 50000 + CutCloseHold::kHoldMs - 1, apply);
    Check(applied == 0, "a removed window keeps its cut during the hold");
    CutCloseHold::Due(p, 50000 + CutCloseHold::kHoldMs, apply);
    Check(applied == 1 && p.empty(), "and loses it once the hold ends");
    CutCloseHold::NoteClose(p, 1, 0, 9, 0xFFFFFF00u);
    CutCloseHold::Due(p, 0xFFFFFF00u + CutCloseHold::kHoldMs, apply); // (the tick count wraps)
    Check(applied == 2, "across the tick count's wrap");
    // an arch of two cells moved on by one: the cell it left goes with the adds of its new place, the one it keeps stays
    CutCloseHold::NoteClose(p, 1, 0, 20, 60000, 0xA0), CutCloseHold::NoteClose(p, 1, 0, 21, 60000, 0xA0), CutCloseHold::NoteClose(p, 1, 0, 30, 60000, 0xB0);
    for (const uint32_t e : {22u, 21u}) CutCloseHold::Cancel(p, 1, 0, e), CutCloseHold::Moved(p, 1, 0xA0, 60001);
    Check(p.size() == 2 && CutCloseHold::Due(p, 60002, apply) == 0, "a moved arch waits for the other posts of its move");
    Check(CutCloseHold::Due(p, 60001 + CutCloseHold::kMovedMs, apply) == 1 && p.size() == 1 && p[0].edge == 30, "and leaves its old place then; another object's close waits on");
    Check(CutCloseHold::Due(p, 60000 + CutCloseHold::kHoldMs, apply) == 1 && p.empty(), "for its whole hold");
    for (uint32_t e = 0; e < CutCloseHold::kMax; e++) CutCloseHold::NoteClose(p, 3, 0, e, 0);
    Check(!CutCloseHold::NoteClose(p, 3, 0, 99999, 0), "a full table closes at once (as before)");
}

// The roofed rooms a room-0 lamp edit sends (RoofedSendWanted, from SameStoryRoofed: the changed-room walk and the tail of an
// edit that marks no room). A kitchen behind glass doors saw a door of sconce A (red to green) and took it; a hall saw lamp B
// only; a shed far off saw none.
void RoofedSendChecks() {
    const uintptr_t A = 0x6FB0F730, B = 0x6FB11650, C = 0x6FB20000;
    const std::vector<uintptr_t> kitchenSeen{A, B}, hallSeen{B}, none;
    const YardBox kitchen{20.0f, 18.0f, 26.0f, 23.0f}, hall{10.0f, 10.0f, 14.0f, 14.0f}, shed{40.0f, 40.0f, 42.0f, 42.0f};
    const std::vector<uintptr_t> editA{A}, all{A, B, C};
    const std::vector<RoofedAt> noAt;
    // a colour, an intensity or a switch (1): only the rooms that saw a door of the edited lamp
    Check(RoofedSendWanted(true, kitchenSeen, kitchen, true, 1, editA, noAt, false), "a sconce recoloured: the room behind its glass doors is sent");
    Check(!RoofedSendWanted(true, hallSeen, hall, true, 1, editA, noAt, false), "a room that took another lamp is not sent");
    Check(!RoofedSendWanted(false, none, shed, true, 1, editA, noAt, false), "a room that saw no lamp is not sent");
    // no edited lamp known (a delta abandoned): every room that took one of room 0's lamps
    Check(RoofedSendWanted(true, hallSeen, hall, false, 1, all, noAt, false) && !RoofedSendWanted(false, none, shed, false, 1, all, noAt, false),
          "edited lamps unknown: the rooms that took a lamp");
    // a move (3): also the rooms the lamp reaches from where it is now, and every room when it cannot be placed
    const std::vector<RoofedAt> nearHall{{12.0f, 16.0f, 4.0f}};
    Check(RoofedSendWanted(false, none, hall, true, 3, editA, nearHall, true), "a sconce moved next to a room it never saw: sent");
    Check(!RoofedSendWanted(false, none, shed, true, 3, editA, nearHall, true), "a room beyond its reach: not sent");
    Check(RoofedSendWanted(false, none, shed, true, 3, editA, noAt, false), "a moved lamp with no place: sent");
    // a lamp removed or added (2): never precise, the rooms that took a lamp or that one can reach
    Check(RoofedSendWanted(true, kitchenSeen, kitchen, false, 2, all, noAt, true) && !RoofedSendWanted(false, none, shed, false, 2, all, nearHall, true),
          "a lamp removed: the rooms that took one, not a room out of reach");
}

// Windows the game closed again (CutRec::closed, ApplyCutPost, KeepBuiltWindows, UnlitWindows). In game the camera closed the
// windows of the wall it looked through ('windows 6 -> 3') and kept them closed while it stayed, every window light kept;
// the kitchen behind them took the courtyard sconce through 5 openings or 8 depending on the camera.
void ClosedWindowChecks() {
    const uint32_t k = EdgeKey(5, 4, 6, 4);
    CutRec win;
    win.kind = kCutWindow;
    CutRec door;
    door.kind = kCutDoor;
    std::unordered_map<uint32_t, CutRec> edges;
    Check(ApplyCutPost(edges, k, true, win) == 1, "a window posted: a new generation");
    Check(ApplyCutPost(edges, k, false, CutRec{}) == 0 && edges.count(k) && edges[k].closed == 1, "a camera close of a window: marked closed, no new generation");
    Check(ApplyCutPost(edges, k, false, CutRec{}) == 0 && edges[k].closed == 1, "a repeated close changes nothing");
    Check(ApplyCutPost(edges, k, true, win) == 0 && edges[k].closed == 0, "the window posted again: the mark cleared, no new generation");
    ApplyCutPost(edges, k, false, CutRec{});
    edges[k].closed = 2; // (the grid left it out: no window light in its cell)
    Check(ApplyCutPost(edges, k, true, win) == 1 && edges[k].closed == 0, "a window put back after it was left out: a new generation");
    const uint32_t d = EdgeKey(6, 4, 7, 4);
    ApplyCutPost(edges, d, true, door);
    Check(ApplyCutPost(edges, d, false, CutRec{}) == 2, "a door's close keeps the hold (cut_close_hold.h)");
    Check(ApplyCutPost(edges, EdgeKey(1, 1, 2, 1), false, CutRec{}) == 0, "a close of an edge with no cut changes nothing");
    // the grid: the window of DoorRule's wall z = 4, cell x = 5, closed by the camera, its panes in front of each face
    DoorRule rule(kCutWindow, kCutDoor, true);
    std::vector<std::pair<uint32_t, CutRec>> cuts = rule.cuts;
    cuts[0].second.closed = 1;
    const GlassLight in{5.5f, 1.5f, 3.95f, 0.3f, 0.5f, 0.0f}, out{5.5f, 1.5f, 4.05f, 0.3f, 0.5f, 0.0f};
    std::unordered_set<uint32_t> leftOut;
    std::vector<std::pair<uint32_t, CutRec>> closed;
    auto kept = KeepBuiltWindows(rule.b.g, cuts, {in, out}, leftOut, &closed);
    Check(kept.size() == 2 && leftOut.empty() && closed.size() == 1, "a camera-closed window with its pane lights stays open");
    kept = KeepBuiltWindows(rule.b.g, cuts, {GlassLight{5.5f, 1.5f, 4.05f}}, leftOut, &closed);
    Check(kept.size() == 2 && leftOut.empty(), "a window light with no size read keeps it too (a round window)");
    kept = KeepBuiltWindows(rule.b.g, cuts, {}, leftOut, &closed);
    Check(kept.size() == 1 && leftOut.count(k) && kept[0].first == d, "a deleted window (no window light) closes");
    kept = KeepBuiltWindows(rule.b.g, cuts, {GlassLight{6.5f, 1.5f, 4.05f, 0.3f, 0.5f, 0.0f}, GlassLight{5.5f, 1.5f, 5.0f}}, leftOut, &closed);
    Check(leftOut.count(k), "the next cell's pane, or a light 1 m inside the room, does not keep it");
    kept = KeepBuiltWindows(rule.b.g, rule.cuts, {}, leftOut, &closed);
    Check(kept.size() == 2 && leftOut.empty() && closed.empty(), "an open window is never left out by its lights");
    // placed: the kept window lets the lamp through, the left-out one does not
    DoorRule hidden(kCutWindow, kCutDoor, true), gone(kCutWindow, kCutDoor, true);
    for (DoorRule* r : {&hidden, &gone}) {
        r->b.g.openings.clear(), r->b.g.cutsOnWall = r->b.g.cutsClosed = r->b.g.glassDoors = 0;
        for (int& n : r->b.g.kinds) n = 0;
        for (GridEdge& e : r->b.g.edges) e.open = 0;
    }
    PlaceGridOpenings(hidden.b.g, KeepBuiltWindows(hidden.b.g, cuts, {in, out}, leftOut, &hidden.b.g.closedWindows), true, {}, [](const CutRec&, GridOpening&) {});
    PlaceGridOpenings(gone.b.g, KeepBuiltWindows(gone.b.g, cuts, {}, leftOut, &gone.b.g.closedWindows), true, {}, [](const CutRec&, GridOpening&) {});
    const float hidPass = Pass(hidden.b.g, 5.5f, 1.5f, 1.0f, 5.5f, 1.5f, 6.5f), gonePass = Pass(gone.b.g, 5.5f, 1.5f, 1.0f, 5.5f, 1.5f, 6.5f);
    std::printf("closed windows: a camera-closed window passes %.3f of the lamp, a deleted one %.3f\n", hidPass, gonePass);
    Check(Glass(hidPass) && gonePass < 0.05f, "a camera-closed window passes the light through its glass, a deleted one blocks it");
    // EnsureStoryGrid's stamp: the same lights give the same stamp; the lights of a window gone (open or closed) change it
    const uint64_t hid = GlazedSig(UnlitWindows(hidden.b.g, {in, out}));
    Check(hid == GlazedSig(UnlitWindows(hidden.b.g, {in, out})) && hid == 0, "a camera close with its lights kept: no rebuild");
    Check(GlazedSig(UnlitWindows(hidden.b.g, {})) != hid, "its lights gone (deleted): built again");
    Check(GlazedSig(UnlitWindows(rule.b.g, {})) != 0, "an open window whose lights went: built again (its close may come later)");
}

// A camera turn as a later capture logged it: the kitchen's east wall x = 26 holds one window three cells wide, (26,20)..(26,23),
// whose panes the developer log sized u 0.25..1, 0..1 and 0..0.75 (one pane over the three cells, its window lights centred
// in the middle cell); every turn closed its cuts by remove posts and posted them again, the grid went 'windows 6 -> 4' and
// the kitchen gathered with 6 doors, then 8.
void CameraTurnChecks() {
    Builder b(40, 40);
    b.Room(21, 18, 26, 23, 3, true);
    for (int z = 18; z < 23; z++) b.Wall(false, 26, z), b.Wall(false, 21, z);
    b.g.xf = Identity();
    const uint32_t k0 = EdgeKey(26, 20, 26, 21), k1 = EdgeKey(26, 21, 26, 22), k2 = EdgeKey(26, 22, 26, 23);
    CutRec win;
    win.kind = kCutWindow;
    const std::vector<GlassLight> lights{{26.05f, 1.6f, 21.5f, 0.0f, 0.5f, 1.25f}, {25.95f, 1.6f, 21.5f, 0.0f, 0.5f, 1.25f}};
    Check(WindowLightIn(b.g, k1, lights) == 1 && WindowLightIn(b.g, k0, lights) == 2 && WindowLightIn(b.g, k2, lights) == 2,
          "a wide window: its middle cell holds its lights, its end cells a pane over them");
    std::unordered_map<uint32_t, CutRec> edges;
    for (uint32_t k : {k0, k1, k2}) ApplyCutPost(edges, k, true, win);
    int changes = 0, built = 0;
    for (int turn = 0; turn < 5; turn++) {
        for (uint32_t k : {k0, k1, k2}) changes += ApplyCutPost(edges, k, false, CutRec{}) != 0; // the camera turns to that side
        std::vector<std::pair<uint32_t, CutRec>> cuts(edges.begin(), edges.end());
        std::unordered_set<uint32_t> leftOut;
        std::vector<std::pair<uint32_t, CutRec>> closed;
        std::string notes;
        const auto kept = KeepBuiltWindows(b.g, cuts, lights, leftOut, &closed, &notes);
        built += kept.size() == 3 && leftOut.empty() && closed.size() == 3;
        if (turn == 0) std::printf("camera turn: %s\n", notes.c_str());
        for (auto& [k, rec] : edges) rec.closed = leftOut.count(k) ? 2 : 1; // (MarkLeftOutLocked)
        for (uint32_t k : {k0, k1, k2}) changes += ApplyCutPost(edges, k, true, win) != 0; // and away
    }
    Check(changes == 0, "five camera turns: no new cut generation");
    Check(built == 5, "five camera turns: the three cells of the wide window stay open");
    PaneShapes panes;
    std::vector<std::pair<uint32_t, CutRec>> all(edges.begin(), edges.end());
    WindowPanes(b.g, all, lights, panes);
    Check(panes.size() == 3 && std::fabs(panes[k0].u0 - 0.25f) < 1e-4f && std::fabs(panes[k2].u1 - 0.75f) < 1e-4f, "its cells sized as in the capture's log");
}

int main() {
    BakedMaskChecks();
    RoofedSendChecks();
    CameraTurnChecks();
    ClosedWindowChecks();
    PillarLightChecks();
    RaisedWallSpanChecks();
    ArchConeChecks();
    FloorSillChecks();
    StairwellChecks();
    HardTopChecks();
    GroundGateChecks();
    PenumbraChecks();
    GroundSoftChecks();
    DoorRuleChecks();
    GlassDoorChecks();
    WideGlassChecks();
    GlassKeyChecks();
    FoundationChecks();
    InnerChecks();
    InnerRetryChecks();
    OpeningLawChecks();
    InnerNormChecks();
    Builder b(12, 12);
    b.Colonnade(true);
    const StoryGrid& g = b.g;
    YardOutline o;
    std::vector<RoofedDoor> doors;
    RoofedDoors(g, 48, nullptr, 0, o, doors);
    Check(o.any && o.boundary.size() == 16, "the room's outline: its 16 wall edges");
    Check(doors.size() == 2, "the arch's two cells are the room's doors to room 0");
    Check(o.x0 == 4.0f && o.x1 == 8.0f && o.z0 == 4.0f && o.z1 == 8.0f, "the outline's box");
    const uint64_t sig = DoorSig(g, doors);
    Check(sig != 0, "doors give a signature");
    b.g.openings[0].sill += 0.2f; // (its hole sized after the first gather)
    Check(DoorSig(g, doors) != sig, "a door's hole changed: another signature");
    b.g.openings[0].sill -= 0.2f;
    Check(DoorSig(g, doors) == sig, "the same hole: the same signature");

    // a garden post in front of the arch sees its hole; one behind the room or beside it does not
    const float front[3] = {6.0f, 1.8f, 1.5f}, behind[3] = {6.0f, 1.8f, 10.5f}, side[3] = {1.5f, 1.8f, 6.0f};
    float seen = 0.0f, seenBehind = 0.0f, seenSide = 0.0f;
    for (const RoofedDoor& d : doors) {
        seen = std::max(seen, DoorSeen(g, nullptr, front, d));
        seenBehind = std::max(seenBehind, DoorSeen(g, nullptr, behind, d));
        seenSide = std::max(seenSide, DoorSeen(g, nullptr, side, d));
    }
    Check(seen >= 0.99f, "a lamp in front of the arch sees it");
    Check(seenBehind == 0.0f, "a lamp behind the room does not (its back wall)");
    Check(seenSide == 0.0f, "a lamp beside the room does not (its side wall)");
    // a lamp of the story below (a garden post beside a house on a foundation): also tested on that story's walls. Open
    // ground there: it sees the arch; a wall of the story below between it and the arch (a garden wall): it does not
    {
        Builder below(12, 12);
        float open = 0.0f, walled = 0.0f;
        for (const RoofedDoor& d : doors) open = std::max(open, DoorSeen(g, nullptr, front, d, &below.g));
        for (int x = 3; x < 9; x++) below.Wall(true, x, 2);
        for (const RoofedDoor& d : doors) walled = std::max(walled, DoorSeen(g, nullptr, front, d, &below.g));
        Check(open >= 0.99f, "a lamp of the story below with open ground before the arch sees it");
        Check(walled == 0.0f, "a wall of the story below between that lamp and the arch hides it");
    }

    // the lit patch on the floor through the arch, bounded by the jambs: lamp 8 m in front, points 2.5 m inside
    int lit = 0, darkOutside = 0, litOutside = 0, darkInside = 0;
    for (int i = 1; i < 40; i++) {
        const float x = 4.0f + 0.1f * static_cast<float>(i);
        const float p = Pass(g, 6.0f, 1.8f, -4.0f, x, 0.5f, 6.5f);
        if (x <= 4.6f || x >= 7.4f) (p == 0.0f ? darkOutside : litOutside)++;
        else if (x >= 4.85f && x <= 7.15f) (p >= 0.99f ? lit : darkInside)++;
    }
    Check(lit > 0 && darkInside == 0, "every point in line with the hole is lit");
    Check(darkOutside > 0 && litOutside == 0, "points behind the jambs stay dark");

    // a lamp high over the wall: its ray passes over the wall top, then meets the room's own roof
    GridWhy why{};
    Check(Pass(g, 6.0f, 6.0f, 1.5f, 6.0f, 0.5f, 7.0f, &why) == 0.0f && why.roof, "over the wall top the roof closes the room");
    // a ray under the arch's head from a lamp at head height reaches the back wall's foot
    Check(Pass(g, 6.0f, 2.0f, 1.0f, 6.0f, 0.2f, 7.9f, &why) >= 0.99f && why.opening, "through the arch: why.opening");
    // the same room with no opening: no door (fail closed), every inside point dark
    Builder c(12, 12);
    c.Colonnade(false);
    YardOutline o2;
    std::vector<RoofedDoor> none;
    RoofedDoors(c.g, 48, nullptr, 0, o2, none);
    Check(none.empty() && DoorSig(c.g, none) == 0, "a closed room has no door");
    Check(Pass(c.g, 6.0f, 1.8f, -4.0f, 6.0f, 0.5f, 6.5f) == 0.0f, "a closed room is dark inside");
    // a window (sill 0.85): a low ray under its sill is blocked, one through it passes
    Builder w(12, 12);
    w.Room(4, 4, 8, 8, 48, true);
    for (int x = 4; x < 8; x++) {
        const int32_t s = w.Wall(true, x, 4);
        w.Wall(true, x, 8);
        if (x == 6) w.Open(s, kCutWindow, 0.85f, 2.25f, 0.1f, 0.9f);
    }
    for (int z = 4; z < 8; z++) w.Wall(false, 4, z), w.Wall(false, 8, z);
    Check(Pass(w.g, 6.5f, 0.3f, 1.0f, 6.5f, 0.3f, 6.0f) == 0.0f, "under a window's sill: blocked");
    Check(Pass(w.g, 6.5f, 1.5f, 1.0f, 6.5f, 1.5f, 6.0f) >= 0.99f, "through a window: lit");
    // an opening into another roofed room is no door to the outside; into a roofless room it is
    Builder r(12, 12);
    r.Colonnade(true);
    r.Room(4, 0, 8, 4, 49, true);
    YardOutline o3;
    std::vector<RoofedDoor> inner;
    RoofedDoors(r.g, 48, nullptr, 0, o3, inner);
    Check(inner.empty(), "an arch into another roofed room is not a door to the outside");
    const int roofless[1] = {49};
    YardOutline o4;
    std::vector<RoofedDoor> yard;
    RoofedDoors(r.g, 48, roofless, 1, o4, yard);
    Check(yard.size() == 2, "an arch into a roofless room is a door to the outside");
    // the signature follows the doors (one arch cell closed again: another signature)
    Builder half(12, 12);
    half.Room(4, 4, 8, 8, 48, true);
    for (int x = 4; x < 8; x++) {
        const int32_t s = half.Wall(true, x, 4);
        half.Wall(true, x, 8);
        if (x == 5) half.Open(s, kCutArch, 0.0f, 2.4f, 0.03f, 1.0f);
    }
    for (int z = 4; z < 8; z++) half.Wall(false, 4, z), half.Wall(false, 8, z);
    YardOutline o5;
    std::vector<RoofedDoor> one;
    RoofedDoors(half.g, 48, nullptr, 0, o5, one);
    Check(one.size() == 1 && DoorSig(half.g, one) != sig && DoorSig(half.g, one) != 0, "one arch cell closed: another signature");
    WallCopyChecks();
    OpeningShapeChecks();
    BalanceChecks();
    OpeningColourChecks();
    OpeningFalloffChecks();
    OpeningShareChecks();
    WallFootChecks();
    CutHoldChecks();
    {
        // an indoor lamp taken through an opening: room 0's wall samples sit on the wall's line (0x30 bytes: position, then
        // the normal at +4); the outer face never takes the light of a lamp behind it
        const float outer[8] = {10.0f, 1.5f, 5.0f, 0.0f, 0.0f, 0.0f, -1.0f, 0.0f}; // the outer face looks to -z
        const float inside[3] = {10.5f, 1.8f, 6.05f};                           // the lamp 1.05 m behind it (the room's area light)
        const float yard[3] = {10.0f, 1.5f, 3.0f};                              // a lamp out in front of it
        Check(InnerBehindWall(inside, outer), "a wall's outer face: no light from the lamp behind it");
        Check(!InnerBehindWall(yard, outer), "a wall's face with the lamp in front: lit as before");
        const float floorS[8] = {10.0f, 0.0f, 4.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
        Check(!InnerBehindWall(inside, floorS), "the ground outside the opening: lit as before");
        const float onLine[3] = {11.0f, 1.5f, 5.005f};
        Check(!InnerBehindWall(onLine, outer), "a lamp on the wall's line (within the 1 cm the grid skips): not cut");
    }
    std::printf("Roofed openings: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
