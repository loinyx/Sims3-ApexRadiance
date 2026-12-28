// Offline check of features/sun_windows.h: builds a lot with one window and tests where the sun's patch lands.
// g++ -std=c++20 -D__forceinline=inline -I features -I framework tools/sun_windows_test/sun_windows_test.cpp -o sun_windows_test && ./sun_windows_test
// (-D__forceinline: fast_math.h uses the MSVC keyword)
#include "object_vs.h"
#include "sun_windows.h"
#include "window_mask.h"
#include "window_reach.h"
#include "window_follow.h"
#include "window_light.h"
#include <array>
#include <cstdio>

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); g_fail++; } } while (0)

// a model's meshes: boxes and panes, a mesh each, turned about the upright axis
struct Model {
    struct M { std::vector<float> xyz; std::vector<uint16_t> idx; bool glass = false; };
    std::vector<M> meshes;
    double turn = 0.0;
    void Vertex(M& m, double x, double y, double z) const { m.xyz.push_back(float(x * std::cos(turn) - z * std::sin(turn))), m.xyz.push_back(float(y)), m.xyz.push_back(float(x * std::sin(turn) + z * std::cos(turn))); }
    void Pane(double x0, double y0, double x1, double y1, double z, bool glass, bool fresh = true) {
        if (fresh) meshes.push_back({}), meshes.back().glass = glass;
        M& m = meshes.back();
        const auto at = static_cast<uint16_t>(m.xyz.size() / 3);
        Vertex(m, x0, y0, z), Vertex(m, x1, y0, z), Vertex(m, x0, y1, z), Vertex(m, x1, y1, z);
        for (const int i : {0, 1, 2, 1, 3, 2}) m.idx.push_back(static_cast<uint16_t>(at + i));
    }
    void Box(double x0, double y0, double x1, double y1, double z0 = -0.05, double z1 = 0.05) {
        Pane(x0, y0, x1, y1, z0, false), Pane(x0, y0, x1, y1, z1, false, false);
        M& m = meshes.back();
        const auto side = [&](double xa, double ya, double xb, double yb) {
            const auto at = static_cast<uint16_t>(m.xyz.size() / 3);
            Vertex(m, xa, ya, z0), Vertex(m, xb, yb, z0), Vertex(m, xa, ya, z1), Vertex(m, xb, yb, z1);
            for (const int i : {0, 1, 2, 1, 3, 2}) m.idx.push_back(static_cast<uint16_t>(at + i));
        };
        side(x0, y0, x1, y0), side(x1, y0, x1, y1), side(x1, y1, x0, y1), side(x0, y1, x0, y0);
    }
    void Frame(double x0, double y0, double x1, double y1, double w) { Box(x0, y0, x0 + w, y1), Box(x1 - w, y0, x1, y1), Box(x0 + w, y0, x1 - w, y0 + w), Box(x0 + w, y1 - w, x1 - w, y1); }
    WindowMask::Result Read(bool window) const {
        std::vector<WindowMask::Part> p;
        for (const M& m : meshes) p.push_back({m.xyz.data(), m.xyz.size() / 3, m.idx.data(), m.idx.size() / 3, m.glass});
        return WindowMask::Read(p, window);
    }
};
// whether the light passes at (x along the wall, y up), in the model's metres before it was turned
static int At(const WindowMask::Result& r, double turn, double x, double y) {
    const double wx = x * std::cos(turn), wz = x * std::sin(turn), l2 = r.u[0] * r.u[0] + r.u[2] * r.u[2];
    const double s = ((wx - r.a[0]) * r.u[0] + (wz - r.a[2]) * r.u[2]) / l2, t = (y - r.a[1]) / r.v[1];
    if (s < 0 || s >= 1 || t < 0 || t >= 1) return 0;
    return r.bars[static_cast<size_t>(t * WindowMask::kH) * WindowMask::kW + static_cast<size_t>(s * WindowMask::kW)];
}

static void Norm(float v[3]) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    for (int i = 0; i < 3; i++) v[i] /= l;
}

// A window moved in Build mode (window_follow.h): a room of 4 x 4 m with windows in the cells (1,0) and (3,0) of its wall along x, and one wall along z
static WindowFollow::Light PaneAt(uintptr_t id, float x, float z, bool alongX = true) {
    WindowFollow::Light l;
    l.id = id, l.sized = true;
    l.pane.c[0] = x, l.pane.c[1] = 1.5f, l.pane.c[2] = z;
    l.pane.a1[alongX ? 0 : 2] = 1.0f, l.pane.a2[1] = 1.0f, l.pane.h1 = 0.4f, l.pane.h2 = 0.6f;
    return l;
}
static void OverlapChecks() {
    using SunWindows::Overlap;
    const auto at = [](float x, float z, float w, float y = 0.9f, float h = 1.2f) { return SunWindows::Row{{x, y, z}, {w, 0, 0}, {0, h, 0}}; };
    CHECK(Overlap(at(3, 2, 1.8f), at(4, 2, 1.8f)) && Overlap(at(4, 2, 1.8f), at(3, 2, 1.8f))); // a window of two squares and its place one square on
    CHECK(Overlap(at(3, 2, 2.8f), at(5, 2, 2.8f))); // one of three, two squares on
    CHECK(!Overlap(at(3, 2, 0.9f), at(4, 2, 0.9f)) && !Overlap(at(3, 2, 1.1f), at(4, 2, 1.1f))); // two windows side by side do not overlap, nor by the width of their frames
    CHECK(!Overlap(at(3, 2, 1.8f), at(3, 4, 1.8f))); // nor two in walls two squares apart
    CHECK(!Overlap(at(3, 2, 1.8f), at(3, 2, 1.8f, 3.9f))); // nor two of two storeys
    const SunWindows::Row side{{4, 0.9f, 2}, {0, 0, 1.8f}, {0, 1.2f, 0}};
    CHECK(!Overlap(at(3, 2, 1.8f), side) && !Overlap(side, at(3, 2, 1.8f))); // nor two round a corner
}
// A bay stands out from its wall, and its light with it
static void BayChecks() {
    using namespace WindowFollow;
    RtLampProxy::Lot lot;
    lot.stories.resize(1);
    lot.stories[0].w = lot.stories[0].h = 6;
    for (int i = 0; i < 6; i++) {
        RtLampProxy::Edge e;
        e.x0 = static_cast<float>(i), e.x1 = static_cast<float>(i + 1), e.z0 = e.z1 = 2.0f;
        lot.stories[0].edges.push_back(e);
    }
    const auto cut = [&](RtLampProxy::Lot& l, int x) { auto& e = l.stories[0].edges[static_cast<size_t>(x)]; e.open = true, e.glazed = 1, e.kind = RtLampProxy::kWindowCut; };
    const Closed one{0, 1, 2, 2, 2}, three{0, 3, 2, 4, 2};
    cut(lot, 1);
    State s;
    Plan p = Step(s, lot, {}, {PaneAt(7, 1.5f, 1.55f)}, false, 1000);
    CHECK(p.gone.empty() && p.panes.size() == 1 && s.bays.size() == 1 && s.dark.empty());
    p = Step(s, lot, {one}, {PaneAt(7, 1.5f, 1.55f)}, true, 1016); // the camera looks through its wall
    CHECK(p.gone.empty() && p.panes.size() == 1 && !s.Busy(1016) && !s.InHand(1016) && !s.Dragged(1016));
    p = Step(s, lot, {one}, {PaneAt(7, 2.5f, 4.5f)}, true, 1032); // taken out
    CHECK(p.gone == std::vector<Closed>{one} && p.panes.empty() && s.InHand(1032) && s.Dragged(1032));
    p = Step(s, lot, {one}, {PaneAt(7, 1.5f, 1.5f)}, true, 1048); // held before the place it had, whose hole is shut
    CHECK(p.gone == std::vector<Closed>{one} && p.panes.empty() && s.InHand(1048));
    RtLampProxy::Lot next = lot;
    cut(next, 3);
    p = Step(s, next, {one}, {PaneAt(7, 3.5f, 1.55f)}, true, 1064); // set in further on
    CHECK(p.gone == std::vector<Closed>{one} && p.panes.size() == 1 && !s.InHand(1064) && !s.Busy(1064));
    p = Step(s, next, {one, three}, {PaneAt(7, 3.5f, 1.55f)}, true, 1080); // and the camera turns to that wall at once
    CHECK(p.gone == std::vector<Closed>{one} && p.panes.size() == 1);
    CHECK(s.Dragged(1080) && !s.Dragged(1064 + kSettleMs));
    p = Step(s, next, {one, three}, {PaneAt(7, 3.5f, 1.55f)}, false, 3000); // at rest, the rooms still lit for both holes: the old one stays shut
    CHECK(p.panes.size() == 1 && std::find(p.gone.begin(), p.gone.end(), three) == p.gone.end());
    // a plain window that is carried past an open one: the other one's light is there, so it is no bay
    p = Step(s, next, {}, {PaneAt(7, 3.5f, 1.55f), PaneAt(9, 1.5f, 2.0f), PaneAt(11, 1.5f, 1.5f)}, true, 3016);
    CHECK(p.panes.size() == 2 && s.InHand(3016));
}
static void FollowChecks() {
    using namespace WindowFollow;
    RtLampProxy::Lot lot;
    RtLampProxy::Story st;
    st.w = st.h = 4;
    for (int i = 0; i < 4; i++) {
        RtLampProxy::Edge e;
        e.x0 = static_cast<float>(i), e.x1 = static_cast<float>(i + 1);
        st.edges.push_back(e);
        std::swap(e.x0, e.z0), std::swap(e.x1, e.z1);
        st.edges.push_back(e);
    }
    const auto cut = [&](RtLampProxy::Lot& l, int x) { auto* e = EdgeAt(l, Closed{0, x, 0, x + 1, 0}); e->open = true, e->glazed = 1, e->kind = RtLampProxy::kWindowCut; };
    lot.stories.push_back(st);
    cut(lot, 1), cut(lot, 3);
    const Closed first{0, 1, 0, 2, 0}, second{0, 2, 0, 3, 0};
    const std::vector<Light> home = {PaneAt(10, 1.5f, 0.05f), PaneAt(20, 3.5f, 0.05f)};
    const auto rested = [&] { State s; CHECK(Step(s, lot, {}, home, false, 1000).panes.size() == 2 && !s.Busy(1000)); return s; };

    State s = rested(); // the camera looks through the wall: closed, its light stays
    Plan p = Step(s, lot, {first}, home, true, 1016);
    CHECK(p.gone.empty() && p.panes.size() == 2);
    p = Step(s, lot, {first}, {home[1]}, true, 1032); // (its light out of the lists for a frame)
    CHECK(p.gone.empty() && p.panes.size() == 2 && s.Busy(1032));
    p = Step(s, lot, {first}, home, true, 1048);
    CHECK(p.gone.empty() && p.panes.size() == 2 && !s.Busy(1048));

    s = rested(); // moved to the next cell: the old one is gone in the very frame, before the lot is read again and after
    std::vector<Light> now = {PaneAt(10, 2.5f, 0.05f), home[1]};
    RtLampProxy::Lot next = lot;
    cut(next, 2);
    p = Step(s, next, {first}, now, true, 1016);
    CHECK(p.gone == std::vector<Closed>{first} && p.panes.size() == 2);
    RtLampProxy::Lot seen = next;
    Apply(seen, p);
    CHECK(!EdgeAt(seen, first)->open && EdgeAt(seen, first)->kind == 0 && EdgeAt(seen, second)->open && seen.panes.size() == 2);
    p = Step(s, next, {first, second}, {PaneAt(10, 1.5f, 0.05f), home[1]}, true, 1032); // back again, its cut not posted yet
    CHECK(p.gone == std::vector<Closed>{second});

    s = rested(); // held off the walls: no light by it, nor by any place it was taken through between two frames
    now[0] = PaneAt(10, 2.2f, 2.0f);
    p = Step(s, next, {first, second}, now, true, 1016);
    CHECK(p.gone.size() == 2 && p.panes.size() == 1 && s.Busy(1016));
    for (uint64_t t = 1032; t < 31000; t += 1000) p = Step(s, next, {first, second}, now, true, t);
    CHECK(p.panes.size() == 1 && s.Busy(31000)); // (the player thinks it over)

    s = rested(); // sold
    p = Step(s, lot, {first}, {home[1]}, true, 1016);
    CHECK(p.gone.empty());
    p = Step(s, lot, {first}, {home[1]}, true, 1032);
    p = Step(s, lot, {first}, {home[1]}, true, 1048);
    CHECK(p.gone == std::vector<Closed>{first} && p.panes.size() == 1 && !s.Busy(1048));

    s = {}; // a window that has no light of its own is not gone by having none
    CHECK(Step(s, lot, {}, {home[1]}, false, 1000).panes.size() == 1);
    CHECK(Step(s, lot, {first}, {home[1]}, true, 1016).gone.empty());

    s = rested(); // new glass that is no window: left out while it is carried, there once it stands
    now = {home[0], home[1], PaneAt(30, 2.0f, 2.0f)};
    CHECK(Step(s, lot, {}, now, true, 2000).panes.size() == 2);
    now[2] = PaneAt(30, 2.0f, 2.5f);
    CHECK(Step(s, lot, {}, now, true, 9000).panes.size() == 2 && Step(s, lot, {}, now, true, 18000).panes.size() == 2);
    CHECK(Step(s, lot, {}, now, true, 19001).panes.size() == 3 && Step(s, lot, {}, now, true, 19017).panes.size() == 3);

    RtLampProxy::Edge wide; // a pane of three cells is in each of them
    wide.x0 = 0.0f, wide.x1 = 1.0f;
    Light three = PaneAt(1, 1.5f, 0.05f);
    three.pane.h1 = 1.4f;
    CHECK(InCell(wide, three));
    three.pane.h1 = 0.45f;
    CHECK(!InCell(wide, three));
    wide.base = 3.0f, three.pane.h1 = 1.4f;
    CHECK(!InCell(wide, three)); // (the storey above)
}
// A room on the ground beside a house on a foundation: the storey above has its floor 1.3 m over the room's, but not over it
static void OverShownChecks() {
    RtLampProxy::Lot lot;
    RtLampProxy::Story ground, up;
    ground.w = up.w = 8, ground.h = up.h = 4;
    ground.floorY.assign(32, RtLampProxy::kNoFloor), up.floorY = ground.floorY, up.placed.assign(32, 0);
    up.story = 1, ground.plane = 0.0f, up.plane = 1.3f;
    for (int z = 0; z < 4; z++)
        for (int x = 0; x < 8; x++) {
            if (x < 4) ground.floorY[z * 8 + x] = 0.0f;                                  // the room, under its roof
            else up.floorY[z * 8 + x] = 1.3f, up.placed[z * 8 + x] = 15;                 // the house on its foundation
        }
    RtLampProxy::Edge w; // the room's outer wall, and the house's
    w.x0 = 0, w.x1 = 0, w.z0 = 1, w.z1 = 2, w.kind = RtLampProxy::kWindowCut, w.open = true;
    ground.edges.push_back(w);
    w.x0 = w.x1 = 8, w.base = 1.3f;
    up.edges.push_back(w);
    lot.stories = {ground, up};
    const auto over = [&](int shown, float x, float y, float z) { const float p[3] = {x, y, z}; return WindowReach::OverShown(lot, shown, p); };
    CHECK(!over(0, 1.0f, 2.3f, 1.5f) && !over(0, -0.1f, 2.3f, 1.5f)); // the window's middle, over the plane of the storey above: it stands on the ground
    CHECK(over(0, 6.0f, 1.31f, 1.5f) && over(0, 8.1f, 2.8f, 1.5f) && !over(1, 6.0f, 1.31f, 1.5f)); // what is in the house is hidden with its storey
    CHECK(over(0, 1.0f, 3.2f, 1.5f) && !over(1, 1.0f, 3.2f, 1.5f)); // on the room's roof
    CHECK(!over(0, 20.0f, 0.5f, 1.5f)); // out in the yard
}

int main() {
    OverlapChecks();
    BayChecks();
    FollowChecks();
    OverShownChecks();
    RtLampProxy::Lot lot; // identity lot matrix
    RtLampProxy::Story st;
    RtLampProxy::Edge e;
    e.x0 = 0; e.z0 = 0; e.x1 = 4; e.z1 = 0; e.base = 0;
    e.open = true; e.glazed = 1;
    e.o.u0 = 0.25f; e.o.u1 = 0.75f; e.o.sill = 1.0f;
    for (float& h : e.o.head) h = 2.0f;
    st.edges.push_back(e);
    RtLampProxy::Edge solid = e; solid.open = false; // no opening
    st.edges.push_back(solid);
    RtLampProxy::Edge door = e; door.glazed = 0;    // an opening without glass is not a sun window here
    st.edges.push_back(door);
    lot.stories.push_back(st);

    const std::vector<SunWindows::Row> rows = SunWindows::Build(lot);
    const size_t n = rows.size();
    CHECK(n == 1);
    CHECK(std::fabs(rows[0].a[0] - 1.0f) < 1e-5f && std::fabs(rows[0].a[1] - 1.0f) < 1e-5f);
    CHECK(std::fabs(rows[0].u[0] - 2.0f) < 1e-5f && std::fabs(rows[0].v[1] - 1.0f) < 1e-5f);

    // Window in the plane z = 0, room on the +z side, sun outside on the -z side: L points to -z and up.
    float L[3] = {0.0f, 1.0f, -1.0f};
    Norm(L);
    // A floor point inside the window's shadow: the ray to the sun rises 1 m per metre toward -z. The window spans y 1..2 at z 0,
    // so a floor point (y 0) at z = 1.5 reaches the plane at y = 1.5: inside; x between 1 and 3.
    const float inside[3] = {2.0f, 0.0f, 1.5f};
    CHECK(SunWindows::Hit(rows[0], inside, L, 0.04f) > 0.99f);
    const float tooFar[3] = {2.0f, 0.0f, 3.0f};   // reaches y = 3 at the plane: above the head
    CHECK(SunWindows::Hit(rows[0], tooFar, L, 0.04f) < 0.01f);
    const float tooNear[3] = {2.0f, 0.0f, 0.5f};  // reaches y = 0.5: under the sill
    CHECK(SunWindows::Hit(rows[0], tooNear, L, 0.04f) < 0.01f);
    const float aside[3] = {3.8f, 0.0f, 1.5f};    // beside the window
    CHECK(SunWindows::Hit(rows[0], aside, L, 0.04f) < 0.01f);
    const float outdoors[3] = {2.0f, 0.0f, -1.5f}; // outside, on the sun's side: the plane is behind the ray
    CHECK(SunWindows::Hit(rows[0], outdoors, L, 0.04f) < 0.01f);
    float away[3] = {0.0f, 1.0f, 1.0f};            // the sun on the room's side of the plane: no light through this window
    Norm(away);
    CHECK(SunWindows::Hit(rows[0], inside, away, 0.04f) < 0.01f);
    const float rim[3] = {1.0f, 0.0f, 1.5f};       // on the left jamb line: half
    const float rimHit = SunWindows::Hit(rows[0], rim, L, 0.04f);
    CHECK(rimHit > 0.4f && rimHit < 0.6f);

    // A rotated and moved lot: the same window, in the world after a quarter turn about y and a shift.
    RtLampProxy::Lot lot2 = lot;
    // lot = world x rows: rows are the rotation; world->lot rotation by +90 degrees about y, translation (10, 0, 5)
    const float R[3][3] = {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}};
    for (int i = 0; i < 3; i++) for (int k = 0; k < 3; k++) lot2.worldToLot[i][k] = R[i][k];
    lot2.worldToLot[3][0] = 10; lot2.worldToLot[3][1] = 0; lot2.worldToLot[3][2] = 5;
    CHECK(SunWindows::RigidLot(lot2));
    const std::vector<SunWindows::Row> r2 = SunWindows::Build(lot2);
    CHECK(r2.size() == 1);
    // the window's mid-bottom point in the lot is (2, 1, 0); its world point w satisfies lot = w x rows + t
    const float lotPt[3] = {2.0f, 1.0f, 0.0f};
    float w[3];
    SunWindows::LotToWorld(lot2, lotPt, w, false);
    float back[3];
    for (int k = 0; k < 3; k++) back[k] = w[0] * lot2.worldToLot[0][k] + w[1] * lot2.worldToLot[1][k] + w[2] * lot2.worldToLot[2][k] + lot2.worldToLot[3][k];
    CHECK(std::fabs(back[0] - 2.0f) < 1e-4f && std::fabs(back[1] - 1.0f) < 1e-4f && std::fabs(back[2]) < 1e-4f);

    // A matrix that is not a rotation gives no rows
    RtLampProxy::Lot bad = lot;
    bad.worldToLot[0][0] = 2.0f;
    CHECK(SunWindows::Build(bad).empty());

    // Packed rows give the same hits as Hit() over a grid of floor points
    {
        const SunWindows::Packed k = SunWindows::Pack(rows[0], L);
        int bad = 0;
        for (float x = -1.0f; x <= 5.0f; x += 0.25f)
            for (float z = -2.0f; z <= 4.0f; z += 0.25f) {
                const float pt[3] = {x, 0.0f, z};
                const float a = SunWindows::Hit(rows[0], pt, L, 0.05f), b = SunWindows::HitPacked(k, pt, 100.0f, 0.05f);
                if (std::fabs(a - b) > 1e-3f) bad++;
            }
        CHECK(bad == 0);
        const float reachPt[3] = {2.0f, 0.0f, 1.5f}; // the plane is 1.5 m / cos 45 = 2.12 m along the ray: a reach of 2 m stops it
        CHECK(SunWindows::HitPacked(k, reachPt, 2.0f, 0.05f) < 0.01f);
        CHECK(SunWindows::HitPacked(k, reachPt, 3.0f, 0.05f) > 0.99f);
    }

    // Panes: a vertical pane in the plane z = 0 from the game's window light, two faces 0.1 m apart, give one quad; a skylight none
    {
        RtLampProxy::Lot pl;
        RtLampProxy::GlassPane p;
        p.c[0] = 2; p.c[1] = 1.5f; p.c[2] = 0.05f;
        p.a1[0] = 1; p.a2[1] = 1; // width along x, height along y
        p.h1 = 1.0f; p.h2 = 0.5f;
        pl.panes.push_back(p);
        p.c[2] = -0.05f;
        pl.panes.push_back(p);
        RtLampProxy::GlassPane swapped = p; // the axes the other way round
        swapped.c[0] = 8; swapped.c[2] = 0.0f;
        for (int k = 0; k < 3; k++) std::swap(swapped.a1[k], swapped.a2[k]);
        std::swap(swapped.h1, swapped.h2);
        pl.panes.push_back(swapped);
        RtLampProxy::GlassPane sky = p; // both axes horizontal
        sky.c[0] = 14; sky.a1[0] = 1; sky.a1[1] = 0; sky.a2[1] = 0; sky.a2[2] = 1;
        pl.panes.push_back(sky);
        const std::vector<SunWindows::Row> pr = SunWindows::BuildPanes(pl);
        const size_t pn = pr.size();
        CHECK(pn == 2);
        CHECK(std::fabs(pr[0].a[0] - 1.0f) < 1e-5f && std::fabs(pr[0].a[1] - 1.0f) < 1e-5f && std::fabs(pr[0].a[2]) < 1e-5f);
        CHECK(std::fabs(pr[0].u[0] - 2.0f) < 1e-5f && std::fabs(pr[0].v[1] - 1.0f) < 1e-5f);
        CHECK(std::fabs(pr[1].a[0] - 7.0f) < 1e-5f && std::fabs(pr[1].u[0] - 2.0f) < 1e-5f && std::fabs(pr[1].v[1] - 1.0f) < 1e-5f);
    }


    { // an opening's own picture: it covers the opening, and its depth is metres along the sun's ray
        float L[3] = {0.35f, 0.95f, -0.75f};
        Norm(L);
        const SunWindows::Packed pk = SunWindows::Pack(rows[0], L);
        double m[16];
        CHECK(SunWindows::PictureMatrix(pk, 0.0f, 8.0f, 256, 384, m));
        for (int c = 0; c < 4; c++)
            for (const float t : {0.0f, 3.0f, 8.0f}) {
                double q[4] = {};
                float p[3];
                for (int k = 0; k < 3; k++) p[k] = rows[0].a[k] + ((c & 1) ? rows[0].u[k] : 0.0f) + ((c & 2) ? rows[0].v[k] : 0.0f) - t * L[k];
                for (int i = 0; i < 4; i++) q[i] = m[i * 4] * p[0] + m[i * 4 + 1] * p[1] + m[i * 4 + 2] * p[2] + m[i * 4 + 3];
                CHECK(std::fabs(q[0] - ((c & 1) ? 1.0 : -1.0) + 1.0 / 256) < 1e-4 && std::fabs(q[1] - ((c & 2) ? -1.0 : 1.0) - 1.0 / 384) < 1e-4); // (a quad's corner lies on the picture's, half a pixel aside as Direct3D 9 counts)
                CHECK(std::fabs(q[2] - t / 8.0) < 1e-4 && q[3] == 1.0);
            }
        float along[3] = {1.0f, 0.4f, 0.0f}; // the sun in the opening's plane: no picture
        Norm(along);
        CHECK(!SunWindows::PictureMatrix(SunWindows::Pack(rows[0], along), 0.0f, 8.0f, 256, 384, m));
        CHECK(SunWindows::Rim(0.0f, 0.2f) == 0.5f && SunWindows::Rim(-0.1f, 0.2f) == 0.0f && SunWindows::Rim(0.1f, 0.2f) == 1.0f);
        CHECK(SunWindows::Rim(-0.098f, 0.2f) < 0.001f); // (it leaves nothing at a slant: no line where the edge begins)
    }

    { // how a window's light gets round the walls: a room with a doorway to the next one
        RtLampProxy::Story s;
        const auto wall = [&](float x0, float z0, float x1, float z1) { RtLampProxy::Edge w; w.x0 = x0, w.z0 = z0, w.x1 = x1, w.z1 = z1; s.edges.push_back(w); return s.edges.size() - 1; };
        wall(0, 0, 4, 0), wall(4, 0, 8, 0), wall(0, 0, 0, 5), wall(8, 0, 8, 5), wall(0, 5, 4, 5), wall(4, 5, 8, 5);
        const size_t inner = wall(4, 0, 4, 5);
        s.edges[0].open = true, s.edges[0].glazed = 1, s.edges[0].o.u0 = 0.25f, s.edges[0].o.u1 = 0.75f, s.edges[0].o.sill = 1.0f;
        const float middle[2] = {2.0f, 0.0f}, along[2] = {1.0f, 0.0f}, in[2] = {0.0f, 1.0f};
        const auto reach = [&](bool door) {
            s.edges[inner].open = door, s.edges[inner].o.u0 = 0.4f, s.edges[inner].o.u1 = 0.6f, s.edges[inner].o.sill = 0.0f;
            std::vector<WindowReach::Wall> walls;
            WindowReach::WallsOf(s, walls);
            std::vector<uint8_t> map(WindowReach::kW * WindowReach::kH);
            WindowReach::Map(walls, middle, along, in, 2.0f, map.data());
            return map;
        };
        const auto at = [&](const std::vector<uint8_t>& map, float x, float z) { return map[static_cast<size_t>(z / WindowReach::kCell) * WindowReach::kW + static_cast<size_t>((x - middle[0]) / WindowReach::kCell + WindowReach::kW / 2)]; };
        const auto open = reach(true), shut = reach(false);
        CHECK(at(open, 2.0f, 2.5f) == 255 && at(open, 0.5f, 4.5f) == 255 && at(open, 3.6f, 1.0f) == 255); // its own room
        CHECK(at(shut, 5.0f, 2.5f) == 0 && at(shut, 5.0f, 0.5f) == 0);                                   // the next room behind a wall
        CHECK(at(open, 5.0f, 2.5f) > 100 && at(open, 5.0f, 2.5f) > at(open, 5.0f, 0.5f) && at(open, 5.0f, 0.5f) > 0); // through the door, less round the corner
        CHECK(at(open, 2.0f, 6.0f) == 0);                                                                 // outside
        const float mid3[3] = {2.0f, 1.5f, 0.0f};
        RtLampProxy::Lot l;
        l.stories.push_back(s);
        float floorY = -1.0f;
        CHECK(WindowReach::StoryOf(l, mid3, 1.0f, floorY) == &l.stories[0] && floorY == 0.0f);
        CHECK(!WindowReach::StoryOf(l, mid3, 9.0f, floorY));
    }

    { // the covered porches: a house room (1) of 4 x 3 tiles with a porch (2) of 4 x 2 before it, whose front corner is cut on the diagonal
        const auto plan = [](float front, bool rail, bool dent) {
            RtLampProxy::Story s;
            s.w = 6, s.h = 7;
            s.roofed.assign(42, 0), s.room.assign(168, 0);
            for (int z = 1; z < 6; z++)
                for (int x = 1; x < 5; x++) {
                    s.roofed[z * 6 + x] = 15;
                    for (int q = 0; q < 4; q++) s.room[4 * (z * 6 + x) + q] = z < 3 ? 2 : 1;
                }
            if (dent) s.roofed[6 + 1] = 6, s.room[4 * 7] = s.room[4 * 7 + 3] = 0; // (the quadrants on its high side: 1 and 2)
            const auto wall = [&](float x0, float z0, float x1, float z1, float high) { RtLampProxy::Edge w; w.x0 = x0, w.z0 = z0, w.x1 = x1, w.z1 = z1, w.topL = w.topM = w.topR = high; s.edges.push_back(w); };
            wall(1, 3, 5, 3, 3), wall(1, 6, 5, 6, 3), wall(1, 3, 1, 6, 3), wall(5, 3, 5, 6, 3); // the house (walls of any length)
            if (!rail) wall(dent ? 2.0f : 1.0f, 1, 5, 1, front), wall(1, dent ? 2.0f : 1.0f, 1, 3, front), wall(5, 1, 5, 3, front);
            if (dent && !rail) wall(1, 2, 2, 1, front);
            return s;
        };
        using Rooms = std::vector<std::pair<int, int>>;
        for (const bool dent : {false, true}) {
            CHECK(SunWindows::AirRooms(plan(0.9f, false, dent)) == Rooms({{0, 2}})); // half walls
            CHECK(SunWindows::AirRooms(plan(3.0f, false, dent)).empty());            // whole ones: a room as any other
            CHECK(SunWindows::AirRooms(plan(3.0f, true, dent)) == Rooms({{0, 2}}));  // railings, which are no walls to the lot
        }
        RtLampProxy::Story gap = plan(3.0f, false, false);
        gap.edges.erase(gap.edges.begin() + 4);
        for (int x = 1; x < 5; x++)
            if (x != 2) { RtLampProxy::Edge w; w.x0 = static_cast<float>(x), w.x1 = x + 1.0f, w.z0 = w.z1 = 1.0f; gap.edges.push_back(w); }
        CHECK(SunWindows::AirRooms(gap).empty()); // one odd tile opens no room
        RtLampProxy::Story under = plan(3.0f, false, false), over = plan(0.9f, false, false); // a gallery over the hall it looks onto
        over.story = 1;
        for (int t = 0; t < 42; t++) under.roofed[t] = 15;
        for (int32_t& r : under.room) r = 7;
        CHECK(SunWindows::AirRooms(over, &under, {{0, 7}}).empty() && SunWindows::AirRooms(over, &under, {{0, 6}}) == Rooms({{1, 2}}));
        gap.room.clear();
        CHECK(SunWindows::AirRooms(gap).empty()); // the rooms not known
    }

    // whether a place on the screen lies in a convex outline
    const auto holds = [](const SunWindows::Outline& o, double x, double y) {
        for (int i = 0; i < o.n; i++) {
            const double *a = o.at[i], *b = o.at[(i + 1) % o.n];
            if ((b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0]) < -1e-6) return false;
        }
        return o.n > 2;
    };
    const auto areaOf = [](const SunWindows::Outline& o) {
        double sum = 0.0;
        for (int i = 0; i < o.n; i++) sum += 0.5 * (o.at[i][0] * o.at[(i + 1) % o.n][1] - o.at[(i + 1) % o.n][0] * o.at[i][1]);
        return sum;
    };

    { // the screen box of a glow holds every point the glow reaches, from any camera
        unsigned seed = 7;
        const auto rnd = [&seed](float lo, float hi) { return lo + (hi - lo) * static_cast<float>((seed = seed * 1664525u + 1013904223u) >> 8) / 16777216.0f; };
        const float W = 1920.0f, H = 1080.0f;
        int lit = 0, outside = 0, inRoom = 0;
        double boxes = 0.0, outlines = 0.0;
        float worst = 0.0f; // how far the shader's sums (GlowOf) are from those numbers
        for (int n = 0; n < 20000; n++) {
            const float az = rnd(0.0f, 6.283f), el = rnd(0.1f, 1.4f), reach = rnd(2.0f, 12.0f), spread = rnd(0.4f, 4.0f), stretch = rnd(1.0f, 4.0f), w = rnd(0.5f, 3.0f), h = rnd(0.5f, 2.2f), sill = rnd(0.0f, 1.0f);
            const SunWindows::Row r = {{0, sill, 0}, {w, 0, 0}, {0, h, 0}};
            const float sun[3] = {std::cos(az) * std::cos(el), std::sin(el), -std::fabs(std::sin(az)) * std::cos(el) - 0.02f};
            const float yaw = rnd(0.0f, 6.283f), pit = rnd(-1.4f, 0.4f), eye[3] = {rnd(-15, 15), rnd(0.5f, 12), rnd(-15, 15)};
            const float axis[3][3] = {{-std::sin(yaw) * 1.17f, 0, std::cos(yaw) * 1.17f}, {-std::cos(yaw) * std::sin(pit) * 2.07f, std::cos(pit) * 2.07f, -std::sin(yaw) * std::sin(pit) * 2.07f}, {std::cos(yaw) * std::cos(pit), std::sin(pit), std::sin(yaw) * std::cos(pit)}};
            float vp[4][4], box[4];
            for (int i = 0; i < 4; i++) {
                const float* a = axis[i < 2 ? i : 2];
                for (int k = 0; k < 3; k++) vp[i][k] = a[k];
                vp[i][3] = -(a[0] * eye[0] + a[1] * eye[1] + a[2] * eye[2]);
            }
            const bool on = SunWindows::GlowBox(vp, r, sun, reach, spread, stretch, W, H, box);
            SunWindows::Outline all, some;
            float same[4];
            const SunWindows::GlowRoom room = {rnd(-6.0f, 0.0f), rnd(0.0f, 6.0f), rnd(0.5f, 8.0f), sill};
            const bool onAll = SunWindows::GlowBox(vp, r, sun, reach, spread, stretch, W, H, same, &all), onSome = SunWindows::GlowBox(vp, r, sun, reach, spread, stretch, W, H, same, &some, &room);
            all.Close(SunWindows::kBoxGrow, W, H), some.Close(SunWindows::kBoxGrow, W, H);
            CHECK(on == onAll);
            if (onSome) outlines += areaOf(some);
            if (on) boxes += double(box[2] - box[0]) * (box[3] - box[1]);
            const float flat = std::max(std::sqrt(sun[0] * sun[0] + sun[2] * sun[2]), 0.001f), sg = SunWindows::GlowSize(r, spread);
            for (int m = 0; m < 20; m++) { // (the shader's own numbers for a point of the storey: how far it is, level with itself, from the middle of the beam)
                const float p[3] = {rnd(-12, 14), rnd(0.0f, 2.9f), rnd(0.05f, 14)};
                const float back = (sill + 0.5f * h - p[1]) / std::max(sun[1], 0.05f), dx = p[0] - 0.5f * w + sun[0] * back, dz = p[2] + sun[2] * back;
                if (back > 1.1f * reach || back < -1.0f) continue;
                const float ga = (dx * sun[0] + dz * sun[2]) / flat, gd = (std::max(dx * dx + dz * dz - ga * ga, 0.0f) + ga * ga / (stretch * stretch)) / (6.76f * sg * sg);
                const SunWindows::GlowSums sums = SunWindows::GlowOf(r, sun, reach, spread, stretch);
                const auto of = [&](const float k[4]) { return k[0] * p[0] + k[1] * p[1] + k[2] * p[2] + k[3]; };
                worst = std::max(worst, std::fabs(of(sums.across) * of(sums.across) + of(sums.along) * of(sums.along) - gd) / (1.0f + gd));
                if (gd >= 0.8f) continue; // (past it under one percent of the glow is left)
                float q[4];
                for (int i = 0; i < 4; i++) q[i] = vp[i][0] * p[0] + vp[i][1] * p[1] + vp[i][2] * p[2] + vp[i][3];
                if (q[3] < 0.02f || std::fabs(q[0]) > q[3] || std::fabs(q[1]) > q[3]) continue;
                lit++;
                const float x = (q[0] / q[3] * 0.5f + 0.5f) * W, y = (0.5f - q[1] / q[3] * 0.5f) * H;
                outside += !on || x < box[0] || x > box[2] || y < box[1] || y > box[3] || !holds(all, x, y);
                if (p[0] - 0.5f * w < room.s0 || p[0] - 0.5f * w > room.s1 || p[2] > room.in) continue;
                inRoom++, outside += !onSome || !holds(some, x, y);
            }
        }
        std::printf("glow box: %d points lit, %d of them in the window's room, %d outside it; the outline takes %.0f%% of the box; the sums are %.1e off\n", lit, inRoom, outside, 100.0 * outlines / boxes, worst);
        CHECK(lit > 3000 && inRoom > 1000 && outside == 0 && outlines < 0.5 * boxes && worst < 1e-3f);
    }

    { // the screen box of a beam: every point the shader lights lies in it, from any camera, also with the beam passing the camera
        unsigned seed = 1;
        const auto rnd = [&seed](float lo, float hi) { return lo + (hi - lo) * static_cast<float>((seed = seed * 1664525u + 1013904223u) >> 8) / 16777216.0f; };
        const float W = 1920.0f, H = 1080.0f;
        int lit = 0, outside = 0, cut = 0, hidden = 0;
        for (int n = 0; n < 20000; n++) {
            const float th = rnd(0.0f, 6.283f), w = rnd(0.3f, 4.0f), az = rnd(0.0f, 6.283f), el = rnd(0.05f, 1.4f), edge = rnd(0.01f, 0.3f), reach = rnd(1.0f, 20.0f);
            const SunWindows::Row r = {{rnd(-15, 15), rnd(0, 6), rnd(-15, 15)}, {w * std::cos(th), 0, w * std::sin(th)}, {0, rnd(0.3f, 2.5f), 0}};
            const float sun[3] = {std::cos(az) * std::cos(el), std::sin(el), std::sin(az) * std::cos(el)};
            const float yaw = rnd(0.0f, 6.283f), pit = rnd(-1.4f, 0.4f), eye[3] = {rnd(-25, 25), rnd(0.5f, 20), rnd(-25, 25)};
            const float axis[3][3] = {{-std::sin(yaw) * 1.17f, 0, std::cos(yaw) * 1.17f}, // right, up and forward, the first two over the view's half size
                                      {-std::cos(yaw) * std::sin(pit) * 2.07f, std::cos(pit) * 2.07f, -std::sin(yaw) * std::sin(pit) * 2.07f},
                                      {std::cos(yaw) * std::cos(pit), std::sin(pit), std::sin(yaw) * std::cos(pit)}};
            float vp[4][4];
            for (int i = 0; i < 4; i++) {
                const float* a = axis[i < 2 ? i : 2];
                for (int k = 0; k < 3; k++) vp[i][k] = a[k];
                vp[i][3] = -(a[0] * eye[0] + a[1] * eye[1] + a[2] * eye[2]);
            }
            float box[4];
            SunWindows::Outline shape;
            const bool on = SunWindows::BeamBox(vp, r, sun, reach, 0.5f * edge, W, H, box, &shape);
            shape.Close(SunWindows::kBoxGrow, W, H);
            const SunWindows::Packed pk = SunWindows::Pack(r, sun);
            hidden += !on;
            bool passes = false;
            for (int m = 0; m < 40; m++) {
                const float a = rnd(-0.1f, 1.1f), b = rnd(-0.1f, 1.1f), t = rnd(0.0f, reach);
                float p[3], q[4];
                for (int k = 0; k < 3; k++) p[k] = r.a[k] + a * r.u[k] + b * r.v[k] - t * sun[k];
                for (int i = 0; i < 4; i++) q[i] = vp[i][0] * p[0] + vp[i][1] * p[1] + vp[i][2] * p[2] + vp[i][3];
                passes |= q[3] <= 0.0f;
                if (q[3] < 0.1f || std::fabs(q[0]) > q[3] || std::fabs(q[1]) > q[3] || !(SunWindows::HitPacked(pk, p, reach, edge) > 0.0f)) continue;
                const float x = (q[0] / q[3] * 0.5f + 0.5f) * W, y = (0.5f - q[1] / q[3] * 0.5f) * H;
                lit++, outside += !on || x < box[0] || x > box[2] || y < box[1] || y > box[3] || !holds(shape, x, y);
            }
            cut += on && passes;
        }
        CHECK(lit > 50000 && cut > 50 && hidden > 5000); // (the cases are met)
        CHECK(outside == 0);

        // a lit room's light out of its window: nothing the shader lights (its clip, no bars and no shade) lies outside the outline it is drawn in
        lit = outside = hidden = 0;
        int past = 0;
        for (int n = 0; n < 20000; n++) {
            const float th = rnd(0.0f, 6.283f), w = rnd(0.2f, 4.0f), size = rnd(0.02f, 1.2f), power = std::exp(rnd(-3.0f, 4.0f)), far = 11.0f;
            const SunWindows::Row r = {{rnd(-15, 15), rnd(0, 6), rnd(-15, 15)}, {w * std::cos(th), 0, w * std::sin(th)}, {0, rnd(0.2f, 2.5f), 0}};
            const float back = rnd(0.2f, 6.0f), lu = rnd(-1.0f, 2.0f), lv = rnd(-0.5f, 1.8f), out[3] = {-std::sin(th), 0.0f, std::cos(th)};
            float lamp[3], vp[4][4], box[4];
            for (int k = 0; k < 3; k++) lamp[k] = r.a[k] + lu * r.u[k] + lv * r.v[k] - back * out[k];
            const float yaw = rnd(0.0f, 6.283f), pit = rnd(-1.4f, 0.4f), eye[3] = {rnd(-25, 25), rnd(0.5f, 20), rnd(-25, 25)};
            const float axis[3][3] = {{-std::sin(yaw) * 1.17f, 0, std::cos(yaw) * 1.17f}, {-std::cos(yaw) * std::sin(pit) * 2.07f, std::cos(pit) * 2.07f, -std::sin(yaw) * std::sin(pit) * 2.07f}, {std::cos(yaw) * std::cos(pit), std::sin(pit), std::sin(yaw) * std::cos(pit)}};
            for (int i = 0; i < 4; i++) {
                const float* a = axis[i < 2 ? i : 2];
                for (int k = 0; k < 3; k++) vp[i][k] = a[k];
                vp[i][3] = -(a[0] * eye[0] + a[1] * eye[1] + a[2] * eye[2]);
            }
            const SunWindows::LampView view = SunWindows::ViewFrom(r, lamp);
            const float reach = SunWindows::LampReach(power, view, size, far);
            SunWindows::Outline shape;
            const bool on = SunWindows::LampBox(vp, r, view, lamp, reach, size, W, H, box, &shape);
            shape.Close(SunWindows::kBoxGrow, W, H);
            hidden += !on;
            for (int m = 0; m < 60; m++) {
                const float t = rnd(0.0f, far), a = rnd(-0.4f, 1.4f), b = rnd(-0.4f, 1.4f), wide = (view.back + t) / view.back; // (a, b: where its line to the lamp crosses the opening)
                float p[3], q[4], c[3];
                for (int k = 0; k < 3; k++) p[k] = lamp[k] + (r.a[k] + a * r.u[k] + b * r.v[k] - lamp[k]) * wide;
                if (!SunWindows::LampCross(view, p, c)) continue;
                const float s = c[2] / (view.back + c[2]), e = 0.03f + 2.0f * size * s, rise = std::clamp((c[2] - 0.04f) / 0.14f, 0.0f, 1.0f), x = std::clamp((c[2] / far - 0.4f) / 0.6f, 0.0f, 1.0f);
                const float h = SunWindows::Rim(c[0], e) * SunWindows::Rim(view.X[2] - c[0], e) * SunWindows::Rim(c[1], e) * SunWindows::Rim(view.X[3] - c[1], e) * rise * rise * (3.0f - 2.0f * rise) * (1.0f - x * x * (3.0f - 2.0f * x));
                float d2 = 0.0f;
                for (int k = 0; k < 3; k++) d2 += (lamp[k] - p[k]) * (lamp[k] - p[k]);
                for (int i = 0; i < 4; i++) q[i] = vp[i][0] * p[0] + vp[i][1] * p[1] + vp[i][2] * p[2] + vp[i][3];
                if (!(h * power / std::max(d2, 0.04f) > SunWindows::kLampLeast) || q[3] < 0.1f || std::fabs(q[0]) > q[3] || std::fabs(q[1]) > q[3]) continue;
                const float px = (q[0] / q[3] * 0.5f + 0.5f) * W, py = (0.5f - q[1] / q[3] * 0.5f) * H;
                lit++, past += c[0] < 0.0f || c[0] > view.X[2] || c[1] < 0.0f || c[1] > view.X[3];
                outside += !on || px < box[0] || px > box[2] || py < box[1] || py > box[3] || !holds(shape, px, py);
            }
        }
        CHECK(lit > 20000 && past > 1000 && hidden > 2000); // (the cases are met; past: in the soft edge beyond the opening's own)
        CHECK(outside == 0);
    }

    // a frame as deep as the wall, and light at a slant: what gets through is what a straight line through the frame says, whichever of its two panes the game
    // draws and however the window is turned; a handle takes nothing off a whole side
    {
        uint32_t seed = 4242u;
        const auto rnd = [&seed](float lo, float hi) { return lo + (hi - lo) * static_cast<float>((seed = seed * 1664525u + 1013904223u) >> 8) / 16777216.0f; };
        int lit = 0, dark = 0, wrong = 0;
        for (int n = 0; n < 60; n++) {
            const double w = rnd(0.5f, 2.5f), h = rnd(0.6f, 2.6f), y0 = rnd(0.05f, 1.2f), in = rnd(0.02f, 0.16f), out = rnd(0.02f, 0.16f);
            const float side = rnd(0, 1) < 0.5f ? -1.0f : 1.0f; // the sun's side of the wall
            float sun[3] = {rnd(-1.8f, 1.8f), rnd(0.1f, 2.5f), side}; // (in the model's space)
            float edge[2][4];
            SunWindows::Packed k[2];
            for (int pane = 0; pane < 2; pane++) {
                Model m;
                m.turn = 0.78539816339744831 * (n % 4); // (a model lies along x, z or half way between)
                const double z0 = side > 0 ? -in : -out, z1 = side > 0 ? out : in, z = pane ? z0 + 0.012 : z1 - 0.012;
                m.Box(-0.07, y0 - 0.07, 0.0, y0 + h + 0.07, z0, z1), m.Box(w, y0 - 0.07, w + 0.07, y0 + h + 0.07, z0, z1);
                m.Box(0.0, y0 - 0.07, w, y0, z0, z1), m.Box(0.0, y0 + h, w, y0 + h + 0.07, z0, z1);
                m.Pane(-0.01, y0 - 0.01, w + 0.01, y0 + h + 0.01, z, true);
                if (n % 3 == 0) m.Box(-0.05, y0 + 0.3, -0.01, y0 + 0.36, side * -0.3, 0.0); // the handle
                const WindowMask::Result shape = m.Read(true);
                CHECK(shape.ok());
                SunWindows::Row r;
                for (int j = 0; j < 3; j++) r.a[j] = shape.a[j], r.u[j] = shape.u[j], r.v[j] = shape.v[j];
                const float s[3] = {float(sun[0] * std::cos(m.turn) - sun[2] * std::sin(m.turn)), sun[1], float(sun[0] * std::sin(m.turn) + sun[2] * std::cos(m.turn))};
                float L[3] = {s[0], s[1], s[2]};
                Norm(L);
                k[pane] = SunWindows::Pack(r, L);
                float deep[2];
                SunWindows::Through(r, k[pane], L, shape.frame, edge[pane], deep);
                for (int j = 0; j < 400; j++) {
                    const double far = rnd(0.3f, 4.0f), x = rnd(-0.6f, 1.6f) * w, y = y0 + rnd(-0.4f, 1.4f) * h; // where the line crosses z = 0, and how far in it is followed
                    const double px = x + sun[0] * -far, py = y + sun[1] * -far, pz = side * -far;               // (sun[2] is side: 1 across the wall)
                    const float p[3] = {float(px * std::cos(m.turn) - pz * std::sin(m.turn)), float(py), float(px * std::sin(m.turn) + pz * std::cos(m.turn))};
                    const float t = k[pane].N[3] - (k[pane].N[0] * p[0] + k[pane].N[1] * p[1] + k[pane].N[2] * p[2]);
                    float c[2];
                    c[0] = p[0] * k[pane].U[0] + p[1] * k[pane].U[1] + p[2] * k[pane].U[2] + k[pane].U[3] + t * k[pane].X[0];
                    c[1] = p[0] * k[pane].V[0] + p[1] * k[pane].V[1] + p[2] * k[pane].V[2] + k[pane].V[3] + t * k[pane].X[1];
                    // how far inside the frame's four sides the line stays, on both faces of the wall
                    const double inside = std::min({x - sun[0] * in, x + sun[0] * out, w - (x - sun[0] * in), w - (x + sun[0] * out), y - sun[1] * in - y0, y + sun[1] * out - y0, y0 + h - (y - sun[1] * in), y0 + h - (y + sun[1] * out)});
                    const double says = std::min({c[0] - edge[pane][0], edge[pane][2] - c[0], c[1] - edge[pane][1], edge[pane][3] - c[1]});
                    if (std::fabs(inside) < 0.02) continue; // (the picture's own steps, and the frame's edge taken a centimetre wide)
                    (inside > 0 ? lit : dark)++;
                    wrong += (inside > 0) != (says > 0);
                }
            }
        }
        CHECK(lit > 5000 && dark > 10000);
        CHECK(wrong == 0);
        if (wrong) std::printf("  %d of %d\n", wrong, lit + dark);
    }

    // a window whose inner and outer halves are two models, each with its own pane: what one lacks is taken from the other, and the light is the whole frame's
    {
        uint32_t seed = 977u;
        const auto rnd = [&seed](float lo, float hi) { return lo + (hi - lo) * static_cast<float>((seed = seed * 1664525u + 1013904223u) >> 8) / 16777216.0f; };
        for (int n = 0; n < 40; n++) {
            const double w = rnd(0.5f, 2.5f), h = rnd(0.6f, 2.6f), y0 = rnd(0.05f, 1.2f), in = rnd(0.04f, 0.5f), out = rnd(0.04f, 0.16f);
            Model m[3]; // the whole, its half at z > 0, its half at z < 0
            WindowMask::Result r[3];
            SunWindows::Row row[3];
            for (int k = 0; k < 3; k++) {
                m[k].turn = 0.78539816339744831 * (n % 4);
                const double z0 = k == 1 ? -0.01 : -out, z1 = k == 2 ? 0.01 : in, side = k == 1 ? 0.004 : 0.0; // (the halves' openings are not quite the same)
                m[k].Box(-0.07, y0 - 0.07, side, y0 + h + 0.07, z0, z1), m[k].Box(w, y0 - 0.07, w + 0.07, y0 + h + 0.07, z0, z1);
                m[k].Box(0.0, y0 - 0.07, w, y0, z0, z1), m[k].Box(0.0, y0 + h, w, y0 + h + 0.07, z0, z1);
                m[k].Pane(-0.01, y0 - 0.01, w + 0.01, y0 + h + 0.01, k == 2 ? -0.009 : 0.009, true);
                r[k] = m[k].Read(true);
                CHECK(r[k].ok());
                for (int j = 0; j < 3; j++) row[k].a[j] = r[k].a[j], row[k].u[j] = r[k].u[j], row[k].v[j] = r[k].v[j];
            }
            for (int k = 1; k < 3; k++) {
                const int other = 3 - k;
                const float off = k == 1 ? 0.0f : 0.018f; // (the pane of the half at z < 0 lies that much before the whole's)
                CHECK(std::fabs(std::fabs(SunWindows::Between(row[k], row[other])) - 0.018f) < 1e-4f);
                WindowMask::Frame f = r[k].frame;
                SunWindows::JoinFrames(row[k], f, row[other], r[other].frame, WindowMask::kLean);
                for (int s = 0; s < 4; s++)
                    for (int front = 0; front < 2; front++)
                        for (int q = 0; q < WindowMask::kLeans; q++) CHECK(std::fabs(f.most[s][front][q] - r[0].frame.most[s][front][q]) < off * WindowMask::kLean[q] + 0.006f);
                const bool frontIn = SunWindows::Between(row[1], row[2]) < 0.0f; // (cross(u, v) points to z > 0)
                CHECK(std::fabs(f.Depth(2, frontIn) - (in + (k == 1 ? -0.009 : 0.009))) < 0.002f);
            }
        }
    }

    // the hour's share of the sun and the moon: day 6:00 to 18:45
    {
        const auto at = [](float hour, bool night, float level = 0.5f, float dawn = 6.0f, float dusk = 18.75f) { std::array<float, 2> r{}; SunWindows::DayParts(hour, dawn, dusk, night, level, r[0], r[1]); return r; };
        CHECK(at(12, false)[0] == 1.0f && at(12, false)[1] == 0.0f && at(0, true)[0] == 0.0f && at(0, true)[1] == 1.0f);
        CHECK(at(6.0f, false)[0] == 0.0f && at(18.75f, false)[0] == 0.0f && at(18.76f, true)[1] < 0.01f && at(5.99f, true)[1] < 0.01f); // (nothing shows where one light gives way to the other)
        CHECK(at(18.0f, false)[0] > 0.3f && at(18.0f, false)[0] < 0.8f && at(23.9f, true)[1] == 1.0f && at(5.0f, true)[1] == 1.0f);
        CHECK(at(19.5f, false, 0.0f, 5.0f, 20.0f)[0] > 0.0f && at(4.0f, true, 1.0f, 5.0f, 20.0f)[1] == 1.0f); // (another season)
        // a clock that does not fit the light the game has (just switched, or not read): the light decides, the smooth night eases it
        CHECK(at(22.0f, false, 0.0f)[0] == 1.0f && at(12.0f, true, 0.0f)[1] == 1.0f && at(NAN, false, 0.0f)[0] == 1.0f && at(12.0f, false, 0.0f, 0.0f, 0.0f)[0] == 1.0f);
    }
    // the weather's share: clear, partly cloudy, overcast, stormy, the world's own
    {
        const float clear[5] = {1, 0, 0, 0, 0}, grey[5] = {0, 0, 2, 0, 0}, storm[5] = {0, 0, 0, 1, 0}, half[5] = {0.5f, 0, 0.5f, 0, 0}, bad[5] = {NAN, 0, 0, 0, 0}, none[5] = {};
        CHECK(SunWindows::DirectShare(clear, 1) == 1.0f && std::fabs(SunWindows::DirectShare(grey, 2) - 0.3f) < 1e-5f && SunWindows::DirectShare(storm, 1) < 0.15f);
        CHECK(std::fabs(SunWindows::DirectShare(half, 1) - 0.65f) < 1e-5f && SunWindows::DirectShare(bad, 1) == 1.0f && SunWindows::DirectShare(none, 0) == 1.0f);
    }
    { // what a window, a door or an arch lets through, read from its meshes, straight and on a diagonal wall
        for (const double turn : {0.0, 1.5707963267948966, 0.78539816339744831, -0.78539816339744831}) {
            Model w; // glass behind a cross of bars
            w.turn = turn, w.Frame(-1, 0.9, 1, 2.2, 0.1), w.Box(-0.05, 1.0, 0.05, 2.1), w.Box(-0.9, 1.5, -0.05, 1.6), w.Pane(-0.95, 0.95, 0.95, 2.15, 0, true);
            WindowMask::Result r = w.Read(true);
            CHECK(r.kind == WindowMask::Kind::Glass && std::fabs(std::hypot(r.u[0], r.u[2]) - 1.8f) < 0.02f && std::fabs(r.v[1] - 1.1f) < 0.02f && std::fabs(r.a[1] - 1.0f) < 0.02f);
            CHECK(At(r, turn, 0.5, 1.55) == 255 && At(r, turn, -0.5, 1.3) == 255 && At(r, turn, -0.5, 1.55) == 0 && At(r, turn, 0.0, 1.2) == 0 && At(r, turn, 0.95, 1.5) == 0);
            CHECK(std::fabs(r.openShare - (1.8 * 1.1 - 0.1 * 1.1 - 0.85 * 0.1) / (1.8 * 1.1)) < 0.01);

            Model a; // an arch: posts and a top with a slanted cut
            a.turn = turn, a.Box(-0.8, 0, -0.6, 2.4), a.Box(0.6, 0, 0.8, 2.4), a.Box(-0.6, 2.1, 0.6, 2.4), a.Box(-0.6, 1.8, -0.4, 2.1);
            r = a.Read(false);
            CHECK(r.kind == WindowMask::Kind::Gap && r.a[1] < 0.02f && std::fabs(std::hypot(r.u[0], r.u[2]) - 1.2f) < 0.02f && std::fabs(r.v[1] - 2.1f) < 0.03f);
            CHECK(At(r, turn, 0.0, 0.05) == 255 && At(r, turn, 0.3, 2.0) == 255 && At(r, turn, -0.5, 1.95) == 0 && At(r, turn, -0.7, 1.0) == 0);
            a.Box(-0.58, 0, 0.58, 2.09, -0.02, 0.02); // and shut by a leaf
            CHECK(!a.Read(false).ok());

            Model d; // a door with a small glass, and one with a fanlight over an open passage
            d.turn = turn, d.Box(-0.45, 0, 0.45, 1.2), d.Box(-0.45, 1.2, -0.2, 2.1), d.Box(0.2, 1.2, 0.45, 2.1), d.Box(-0.2, 1.9, 0.2, 2.1), d.Pane(-0.25, 1.15, 0.25, 1.95, 0, true);
            r = d.Read(false);
            CHECK(r.kind == WindowMask::Kind::Glass && std::fabs(std::hypot(r.u[0], r.u[2]) - 0.4f) < 0.01f && std::fabs(r.v[1] - 0.7f) < 0.02f && std::fabs(r.a[1] - 1.2f) < 0.02f);
            Model f;
            f.turn = turn, f.Box(-0.8, 0, -0.6, 2.6), f.Box(0.6, 0, 0.8, 2.6), f.Box(-0.6, 2.5, 0.6, 2.6), f.Box(-0.6, 2.0, 0.6, 2.1), f.Pane(-0.62, 2.05, 0.62, 2.55, 0, true);
            r = f.Read(false);
            CHECK(r.ok() && r.a[1] < 0.02f && At(r, turn, 0.0, 1.0) == 255 && At(r, turn, 0.0, 2.3) == 255 && At(r, turn, 0.0, 2.05) == 0);

            Model p; // a window whose panes are painted on a solid mesh: light in a window, none in a door
            p.turn = turn, p.Frame(-0.6, 0.9, 0.6, 2.1, 0.08), p.Pane(-0.55, 0.95, 0.55, 2.05, 0, false);
            r = p.Read(true);
            CHECK(r.kind == WindowMask::Kind::Painted && At(r, turn, 0.0, 1.5) == 255 && At(r, turn, -0.56, 1.5) == 0 && !p.Read(false).ok());
        }
        Model bad; // nothing, a mesh with an index outside it, a flat sliver
        CHECK(!bad.Read(true).ok());
        bad.Pane(-0.5, 1, 0.5, 2, 0, true), bad.meshes[0].idx[2] = 77;
        CHECK(!bad.Read(true).ok());
        Model thin;
        thin.Pane(-0.5, 1, 0.5, 1.02, 0, true);
        CHECK(!thin.Read(true).ok());
    }

    { // every opening something stands in: windows, glazed doors and arches let the sun in; a closed door is told of, for the glass it may have
        RtLampProxy::Lot l;
        RtLampProxy::Story t;
        const auto add = [&](uint8_t kind, bool open, bool glazed) { RtLampProxy::Edge o = e; o.kind = kind, o.open = open, o.glazed = glazed, o.x0 = 5.0f * t.edges.size(), o.x1 = o.x0 + 1.0f, t.edges.push_back(o); };
        add(RtLampProxy::kWindowCut, true, true), add(RtLampProxy::kDoorCut, true, true), add(RtLampProxy::kArchCut, true, false), add(RtLampProxy::kDoorCut, true, false), add(RtLampProxy::kDoorCut, false, false), add(0, false, false);
        l.stories.push_back(t);
        const std::vector<SunWindows::Cut> cuts = SunWindows::Cuts(l);
        CHECK(cuts.size() == 5 && SunWindows::Build(l).size() == 3);
        if (cuts.size() == 5) CHECK(cuts[0].through && cuts[1].through && cuts[2].through && !cuts[3].through && !cuts[4].through && cuts[4].row.a[1] < 0.01f && cuts[4].row.v[1] > 2.0f);
    }
    { // a lamp's light out of a window: every line from the lamp through the opening, and no other, lands in it
        SunWindows::Row r;
        const double turn = 0.6, cs = std::cos(turn), sn = std::sin(turn);
        const float a[3] = {10.0f, 20.9f, 30.0f}, u[3] = {static_cast<float>(1.5 * cs), 0.0f, static_cast<float>(1.5 * sn)}, v[3] = {0.0f, 1.3f, 0.0f};
        for (int k = 0; k < 3; k++) r.a[k] = a[k], r.u[k] = u[k], r.v[k] = v[k];
        for (const float side : {1.0f, -1.0f}) {
            const float in[3] = {static_cast<float>(-sn) * side, 0.0f, static_cast<float>(cs) * side}; // into the room
            float lamp[3];
            for (int k = 0; k < 3; k++) lamp[k] = a[k] + 0.4f * u[k] + 1.4f * v[k] + 2.5f * in[k];
            const SunWindows::LampView k = SunWindows::ViewFrom(r, lamp);
            CHECK(std::fabs(k.back - 2.5f) < 1e-4f && std::fabs(k.X[0] - 0.6f) < 1e-4f && std::fabs(k.X[1] - 1.82f) < 1e-4f);
            double m[16];
            CHECK(SunWindows::LampPictureMatrix(k, 0.02f, 10.0f, 256, 384, m));
            for (const float fu : {-0.1f, 0.0f, 0.3f, 1.0f, 1.2f})
                for (const float fv : {-0.2f, 0.1f, 0.9f, 1.1f})
                    for (const float t : {0.02f, 0.5f, 3.0f, 10.0f}) {
                        float p[3], q[3];
                        for (int j = 0; j < 3; j++) { // out of the lamp through (fu, fv) of the opening, t past its plane
                            const float w = a[j] + fu * u[j] + fv * v[j];
                            p[j] = lamp[j] + (w - lamp[j]) * (2.5f + t) / 2.5f;
                        }
                        CHECK(SunWindows::LampCross(k, p, q) && std::fabs(q[0] - fu * 1.5f) < 2e-3f && std::fabs(q[1] - fv * 1.3f) < 2e-3f && std::fabs(q[2] - t) < 2e-3f);
                        double c[4];
                        for (int i = 0; i < 4; i++) c[i] = m[i * 4] * p[0] + m[i * 4 + 1] * p[1] + m[i * 4 + 2] * p[2] + m[i * 4 + 3];
                        CHECK(std::fabs(c[0] / c[3] - (2.0 * fu - 1.0 - 1.0 / 256)) < 4e-3 && std::fabs(c[1] / c[3] - (1.0 + 1.0 / 384 - 2.0 * fv)) < 4e-3);
                        CHECK(std::fabs(c[2] / c[3] - SunWindows::LampDepth(k, 0.02f, 10.0f, t)) < 1e-3);
                        const bool in2 = fu >= 0.0f && fu <= 1.0f && fv >= 0.0f && fv <= 1.0f;
                        CHECK(SunWindows::LampMisses(k, p, 0.001f, 0.0f, 10.1f) == !in2 && !SunWindows::LampMisses(k, p, 3.0f, 0.0f, 10.1f));
                    }
            float back[3], q[3];
            for (int j = 0; j < 3; j++) back[j] = lamp[j] + 0.5f * in[j];
            CHECK(!SunWindows::LampCross(k, back, q) && SunWindows::LampMisses(k, back, 0.1f, -0.8f, 10.0f));
            // the depth of two pictures of one lamp is one scale: a picture that starts farther out fits between its own first depth and 1
            const float from = SunWindows::LampDepth(k, 0.02f, 10.0f, 0.2f);
            for (const float t : {0.3f, 2.0f, 9.0f}) CHECK(std::fabs(from + (1.0f - from) * SunWindows::LampDepth(k, 0.2f, 10.0f, t) - SunWindows::LampDepth(k, 0.02f, 10.0f, t)) < 1e-4f);
        }
        const SunWindows::LampView flat = SunWindows::ViewFrom(r, a);
        double m[16];
        CHECK(flat.back == 0.0f && !SunWindows::LampPictureMatrix(flat, 0.02f, 10.0f, 256, 384, m) && !SunWindows::LampPictureMatrix(SunWindows::LampView{}, 0.02f, 10.0f, 256, 384, m));

        // several lamps as one: a lone lamp stays where it is and as it is, two alike give their middle and a wider source, and their light adds up
        const float in[3] = {0.0f, 0.0f, 1.0f}, one[3] = {0.5f, 1.0f, 3.0f}, two[3] = {-1.5f, 1.0f, 3.0f}, e[3] = {0.3f, 0.2f, 0.1f};
        SunWindows::LampSum s;
        float at[3], size = 0.0f, power[3];
        CHECK(!s.Result(in, at, size, power));
        s.Add(one, 0.12f, e);
        CHECK(s.Result(in, at, size, power) && std::fabs(at[0] - 0.5f) < 1e-5f && std::fabs(size - 0.12f) < 1e-3f);
        const float d2 = 0.25f + 1.0f + 9.0f;
        CHECK(std::fabs(power[0] / d2 * (3.0f / std::sqrt(d2)) - 0.3f) < 1e-4f); // (back on the pane it gives what it was made from)
        s.Add(two, 0.12f, e);
        CHECK(s.Result(in, at, size, power) && std::fabs(at[0] + 0.5f) < 1e-4f && std::fabs(size - std::sqrt(1.0f + 0.12f * 0.12f)) < 1e-3f && std::fabs(s.light[0] - 0.6f) < 1e-5f);
        SunWindows::LampSum near; // a lamp right at the pane is taken back from it
        const float close[3] = {0.0f, 0.5f, 0.1f};
        near.Add(close, 0.1f, e);
        CHECK(near.Result(in, at, size, power) && std::fabs(at[2] - 0.6f) < 1e-5f && std::fabs(at[1] - 0.5f) < 1e-5f);
    }
    { // the game's own sunbeam taken out of a window light, and what comes back of it
        using namespace WindowLight;
        const float sun[3] = {0.81f, 0.85f, 0.89f}, sky[3] = {0.27f, 0.32f, 0.40f};
        CHECK(Back(0.0f, 0.8f) == 0.0f && Back(1.0f, 0.0f) == 0.0f && Back(1.0f, 0.3f) == 0.0f); // the game's beam still there; the sun along the glass
        CHECK(Grow(Back(0.0f, 0.8f), sun[0], sky[0]) == 1.0f && Grow(0.3f, 0.0f, sky[0]) == 1.0f && Grow(0.3f, -1.0f, sky[0]) == 1.0f);
        float before = 0.0f;
        for (int i = 0; i <= 100; i++) { // with the sun turning to the window it only grows, and in small steps
            const float back = Back(1.0f, 0.01f * float(i));
            CHECK(back >= before && back - before < 0.02f && back <= kBounce + 1e-6f);
            before = back;
        }
        for (int k = 0; k < 3; k++) { // it comes in the sun's colour, whatever the sky's
            const float back = Back(1.0f, 0.7f);
            CHECK(std::fabs((Grow(back, sun[k], sky[k]) - 1.0f) * sky[k] - back * sun[k]) < 1e-6f);
            CHECK(std::fabs((Grow(back, sun[k], 3.0f * sky[k]) - 1.0f) * 3.0f * sky[k] - back * sun[k]) < 1e-6f);
        }
        CHECK(Grow(0.3f, 0.8f, 0.0f) == 1.0f); // (a sky with no light has nothing to grow)
    }
    std::printf(g_fail ? "FAILED (%d)\n" : "OK\n", g_fail);
    return g_fail ? 1 : 0;
}
