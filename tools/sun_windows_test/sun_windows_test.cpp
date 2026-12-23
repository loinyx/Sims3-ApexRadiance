// Offline check of features/sun_windows.h: builds a lot with one window and tests where the sun's patch lands.
// g++ -std=c++20 -D__forceinline=inline -I features -I framework tools/sun_windows_test/sun_windows_test.cpp -o sun_windows_test && ./sun_windows_test
// (-D__forceinline: fast_math.h uses the MSVC keyword)
#include "sun_windows.h"
#include "sun_map.h"
#include <cstdio>

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); g_fail++; } } while (0)

static void Norm(float v[3]) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    for (int i = 0; i < 3; i++) v[i] /= l;
}

int main() {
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

    SunWindows::Row rows[SunWindows::kMaxRows];
    const int n = SunWindows::Build(lot, rows, SunWindows::kMaxRows);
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
    SunWindows::Row r2[SunWindows::kMaxRows];
    CHECK(SunWindows::Build(lot2, r2, SunWindows::kMaxRows) == 1);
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
    CHECK(SunWindows::Build(bad, rows, SunWindows::kMaxRows) == 0);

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
        SunWindows::Row pr[SunWindows::kMaxRows];
        const int pn = SunWindows::BuildPanes(pl, pr, SunWindows::kMaxRows);
        CHECK(pn == 2);
        CHECK(std::fabs(pr[0].a[0] - 1.0f) < 1e-5f && std::fabs(pr[0].a[1] - 1.0f) < 1e-5f && std::fabs(pr[0].a[2]) < 1e-5f);
        CHECK(std::fabs(pr[0].u[0] - 2.0f) < 1e-5f && std::fabs(pr[0].v[1] - 1.0f) < 1e-5f);
        CHECK(std::fabs(pr[1].a[0] - 7.0f) < 1e-5f && std::fabs(pr[1].u[0] - 2.0f) < 1e-5f && std::fabs(pr[1].v[1] - 1.0f) < 1e-5f);
    }


    { // the sun's view: a roof over a floor point shadows it, a point beside the roof does not
        float L[3] = {0.6f, 0.5f, -0.2f};
        Norm(L);
        const float roof[18] = {-2, 3, -2, 2, 3, -2, 0, 3, 2, -6, 0, -6, 6, 0, -6, 0, 0, 6}; // a triangle 3 m up over a floor triangle
        SunMap::Frame f;
        CHECK(SunMap::Fit(roof, 6, L, 0.5f, f));
        // the floor point on the sun's ray through the roof's centre point: same (u, v), a larger z
        const float c[3] = {0.0f, 3.0f, -0.67f};
        float down[3];
        for (int k = 0; k < 3; k++) down[k] = c[k] - 3.0f * L[k]; // 3 m further from the sun along the ray
        float uc, vc, zc, ud, vd, zd;
        SunMap::Apply(f, c, uc, vc, zc);
        SunMap::Apply(f, down, ud, vd, zd);
        CHECK(std::fabs(uc - ud) < 1e-4f && std::fabs(vc - vd) < 1e-4f);
        CHECK(zd > zc);
        CHECK(std::fabs((zd - zc) * f.depthSpan - 3.0f) < 1e-3f); // metres along the ray
        CHECK(uc > 0.0f && uc < 1.0f && vc > 0.0f && vc < 1.0f && zc > 0.0f && zd < 1.0f);
        const float beside[3] = {-8.0f, 0.0f, 0.0f}; // off to the side: another (u, v)
        float ub, vb, zb;
        SunMap::Apply(f, beside, ub, vb, zb);
        CHECK(std::fabs(ub - uc) > 0.05f || std::fabs(vb - vc) > 0.05f);
        const float level[3] = {0.0f, 1.0f, 0.0f}; // sun straight up: no frame
        CHECK(!SunMap::Fit(roof, 6, level, 0.5f, f));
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
            const bool on = SunWindows::BeamBox(vp, r, sun, reach, 0.5f * edge, W, H, box);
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
                lit++, outside += !on || x < box[0] || x > box[2] || y < box[1] || y > box[3];
            }
            cut += on && passes;
        }
        CHECK(lit > 50000 && cut > 50 && hidden > 5000); // (the cases are met)
        CHECK(outside == 0);
    }

    std::printf(g_fail ? "FAILED (%d)\n" : "OK\n", g_fail);
    return g_fail ? 1 : 0;
}
